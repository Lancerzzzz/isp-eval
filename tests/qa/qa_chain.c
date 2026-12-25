#include "qa_chain.h"
#include "qa_expected.h"
#include "qa_filechain.h"
#include "qa_util.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int kind_matches_group(qa_case_kind kind, const char *group)
{
    if (group == NULL) {
        return 0;
    }
    if (strcmp(group, "3dnr") == 0) {
        return kind == QA_KIND_3DNR;
    }
    if (strcmp(group, "hdrwdr") == 0) {
        return kind == QA_KIND_HDR || kind == QA_KIND_WDR;
    }
    if (strcmp(group, "alsc") == 0) {
        return kind == QA_KIND_ALSC;
    }
    if (strcmp(group, "ccm") == 0) {
        return kind == QA_KIND_CCM;
    }
    if (strcmp(group, "demosaic") == 0) {
        return kind == QA_KIND_DEMOSAIC;
    }
    return 0;
}

static int group_available(const char *group)
{
    if (strcmp(group, "3dnr") == 0) {
#if defined(QA_HAVE_3DNR)
        return 1;
#else
        return 0;
#endif
    }
    if (strcmp(group, "hdrwdr") == 0) {
#if defined(QA_HAVE_HDRWDR)
        return 1;
#else
        return 0;
#endif
    }
    if (strcmp(group, "alsc") == 0) {
#if defined(QA_HAVE_ALSC)
        return 1;
#else
        return 0;
#endif
    }
    if (strcmp(group, "ccm") == 0) {
#if defined(QA_HAVE_CCM)
        return 1;
#else
        return 0;
#endif
    }
    if (strcmp(group, "demosaic") == 0) {
#if defined(QA_HAVE_DEMOSAIC)
        return 1;
#else
        return 0;
#endif
    }
    return 0;
}

static isp_eval_status call_evaluator(const isp_eval_eval_input *input, const qa_case_expect *c,
                                      isp_eval_module_result *out, isp_eval_error *err)
{
    switch (c->kind) {
    case QA_KIND_3DNR:
#if defined(QA_HAVE_3DNR)
        return isp_eval_eval_3dnr(input, out, err);
#else
        return ISP_EVAL_ERR_UNSUPPORTED;
#endif
    case QA_KIND_HDR:
#if defined(QA_HAVE_HDRWDR)
        return isp_eval_eval_hdr(input, out, err);
#else
        return ISP_EVAL_ERR_UNSUPPORTED;
#endif
    case QA_KIND_WDR:
#if defined(QA_HAVE_HDRWDR)
        return isp_eval_eval_wdr(input, out, err);
#else
        return ISP_EVAL_ERR_UNSUPPORTED;
#endif
    case QA_KIND_ALSC:
#if defined(QA_HAVE_ALSC)
        return isp_eval_eval_alsc(input, out, err);
#else
        return ISP_EVAL_ERR_UNSUPPORTED;
#endif
    case QA_KIND_CCM:
#if defined(QA_HAVE_CCM)
        return isp_eval_eval_ccm(input, out, err);
#else
        return ISP_EVAL_ERR_UNSUPPORTED;
#endif
    case QA_KIND_DEMOSAIC:
#if defined(QA_HAVE_DEMOSAIC)
        return isp_eval_eval_demosaic(input, out, err);
#else
        return ISP_EVAL_ERR_UNSUPPORTED;
#endif
    }
    return ISP_EVAL_ERR_UNSUPPORTED;
}

static isp_eval_status call_evaluator_kind(qa_case_kind kind, const isp_eval_eval_input *input,
                                           isp_eval_module_result *out, isp_eval_error *err)
{
    qa_case_expect fake;
    memset(&fake, 0, sizeof(fake));
    fake.kind = kind;
    return call_evaluator(input, &fake, out, err);
}

static void load_sources(qa_ctx *ctx, const qa_case_expect *c, isp_eval_manifest *m,
                         isp_eval_source **arm_a, isp_eval_source **arm_b,
                         isp_eval_source *refs[ISP_EVAL_REF_KIND_COUNT], int *ok)
{
    isp_eval_error err;
    int k;
    *ok = 1;
    memset(refs, 0, sizeof(isp_eval_source *) * ISP_EVAL_REF_KIND_COUNT);
    isp_eval_error_clear(&err);
    if (isp_eval_file_source_open(&m->arm_a, arm_a, &err) != ISP_EVAL_OK) {
        QA_CHECK(ctx, 0, "%s: open arm_a failed: %s", c->case_id, err.message);
        *ok = 0;
    }
    isp_eval_error_clear(&err);
    if (isp_eval_file_source_open(&m->arm_b, arm_b, &err) != ISP_EVAL_OK) {
        QA_CHECK(ctx, 0, "%s: open arm_b failed: %s", c->case_id, err.message);
        *ok = 0;
    }
    for (k = 0; k < ISP_EVAL_REF_KIND_COUNT; ++k) {
        if (m->refs[k].present && m->refs[k].valid) {
            isp_eval_error_clear(&err);
            if (isp_eval_file_source_open(&m->refs[k].source, &refs[k], &err) != ISP_EVAL_OK) {
                QA_CHECK(ctx, 0, "%s: open ref[%d] failed: %s", c->case_id, k, err.message);
                *ok = 0;
            } else {
                isp_eval_frame_view fv;
                if (isp_eval_source_reset(refs[k], &err) != ISP_EVAL_OK ||
                    isp_eval_source_next(refs[k], &fv, &err) != ISP_EVAL_OK) {
                    QA_CHECK(ctx, 0, "%s: read ref[%d] failed: %s", c->case_id, k, err.message);
                    *ok = 0;
                }
            }
        }
    }
}

static void close_sources(isp_eval_source **arm_a, isp_eval_source **arm_b,
                          isp_eval_source *refs[ISP_EVAL_REF_KIND_COUNT])
{
    int k;
    if (arm_a != NULL && *arm_a != NULL) {
        isp_eval_source_close(*arm_a);
        *arm_a = NULL;
    }
    if (arm_b != NULL && *arm_b != NULL) {
        isp_eval_source_close(*arm_b);
        *arm_b = NULL;
    }
    for (k = 0; k < ISP_EVAL_REF_KIND_COUNT; ++k) {
        if (refs[k] != NULL) {
            isp_eval_source_close(refs[k]);
            refs[k] = NULL;
        }
    }
}

static int result_reason_contains(const isp_eval_module_result *res, const char *needle)
{
    size_t i;
    if (qa_str_contains(res->verdict_reason, needle) || qa_str_contains(res->side_effect_note, needle)) {
        return 1;
    }
    for (i = 0; i < res->metric_count; ++i) {
        if (qa_str_contains(res->metrics[i].invalid_reason, needle)) {
            return 1;
        }
    }
    return 0;
}

static void derive_finalize(isp_eval_outcome target, isp_eval_side_effect_status side, isp_eval_verdict *verdict,
                            const char **reason)
{
    if (target == ISP_EVAL_OUTCOME_INCONCLUSIVE) {
        *verdict = ISP_EVAL_VERDICT_UNVERIFIED;
        *reason = "target_outcome_inconclusive";
        return;
    }
    if (target == ISP_EVAL_OUTCOME_WORSE) {
        *verdict = ISP_EVAL_VERDICT_WORSE;
        *reason = "target_outcome_worse";
        return;
    }
    if (target == ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE) {
        if (side == ISP_EVAL_SIDE_EFFECT_COST) {
            *verdict = ISP_EVAL_VERDICT_WORSE;
            *reason = "side_effect_cost_without_target_improvement";
        } else {
            *verdict = ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE;
            *reason = "target_no_significant_change";
        }
        return;
    }
    /* IMPROVED */
    if (side == ISP_EVAL_SIDE_EFFECT_CLEAN) {
        *verdict = ISP_EVAL_VERDICT_IMPROVED;
        *reason = "target_improved";
    } else if (side == ISP_EVAL_SIDE_EFFECT_COST) {
        *verdict = ISP_EVAL_VERDICT_IMPROVED_WITH_COST;
        *reason = "target_improved_with_side_effect_cost";
    } else {
        *verdict = ISP_EVAL_VERDICT_UNVERIFIED;
        *reason = "side_effect_not_measured";
    }
}

static void verify_result_model(qa_ctx *ctx, const qa_case_expect *c, const isp_eval_module_result *res)
{
    size_t i;
    int valid_targets = 0;
    int invalid_targets = 0;
    isp_eval_outcome exp_target;
    isp_eval_verdict derived_verdict;
    const char *derived_reason = "";

    QA_CHECK(ctx, res->module == c->module, "%s: result.module=%s expected %s", c->case_id,
             isp_eval_module_name(res->module), c->module_token);
    QA_CHECK(ctx, res->metric_count >= 1u && res->metric_count <= ISP_EVAL_MAX_METRICS,
             "%s: metric_count=%lu expected 1..%d", c->case_id, (unsigned long)res->metric_count,
             ISP_EVAL_MAX_METRICS);
    for (i = 0; i < res->metric_count && i < ISP_EVAL_MAX_METRICS; ++i) {
        const isp_eval_metric_result *mr = &res->metrics[i];
        QA_CHECK(ctx, mr->id[0] != '\0' && mr->label[0] != '\0' && mr->unit[0] != '\0',
                 "%s: metric[%lu] has empty id/label/unit", c->case_id, (unsigned long)i);
        QA_CHECK(ctx, mr->role == ISP_EVAL_METRIC_ROLE_TARGET || mr->role == ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                 "%s: metric %s has invalid role %d", c->case_id, mr->id, (int)mr->role);
        QA_CHECK(ctx,
                 mr->direction == ISP_EVAL_DIR_HIGHER_IS_BETTER || mr->direction == ISP_EVAL_DIR_LOWER_IS_BETTER ||
                     mr->direction == ISP_EVAL_DIR_NONE,
                 "%s: metric %s has invalid direction %d", c->case_id, mr->id, (int)mr->direction);
        if (mr->valid) {
            double delta = isp_eval_metric_delta(mr);
            QA_CHECK(ctx, isfinite(mr->a_value) && isfinite(mr->b_value) && isfinite(delta),
                     "%s: metric %s has non-finite valid values", c->case_id, mr->id);
            QA_CHECK(ctx, fabs(delta - (mr->b_value - mr->a_value)) < 1e-9, "%s: metric %s delta mismatch",
                     c->case_id, mr->id);
            QA_CHECK(ctx, mr->invalid_reason[0] == '\0', "%s: valid metric %s has invalid_reason", c->case_id,
                     mr->id);
        } else {
            QA_CHECK(ctx, mr->invalid_reason[0] != '\0', "%s: invalid metric %s missing invalid_reason", c->case_id,
                     mr->id);
        }
        if (mr->role == ISP_EVAL_METRIC_ROLE_TARGET) {
            if (mr->valid) {
                ++valid_targets;
            } else {
                ++invalid_targets;
            }
        }
    }
    QA_CHECK(ctx, valid_targets + invalid_targets >= 1, "%s: no TARGET metric present", c->case_id);
    if (invalid_targets > 0) {
        QA_CHECK(ctx, res->verdict == ISP_EVAL_VERDICT_UNVERIFIED,
                 "%s: invalid TARGET metric must force unverified, got %s", c->case_id,
                 isp_eval_verdict_name(res->verdict));
    }
    if (strcmp(c->expected_verdict, "improved") == 0 || strcmp(c->expected_verdict, "improved_with_cost") == 0) {
        exp_target = ISP_EVAL_OUTCOME_IMPROVED;
    } else if (strcmp(c->expected_verdict, "no_significant_change") == 0) {
        exp_target = ISP_EVAL_OUTCOME_NO_SIGNIFICANT_CHANGE;
    } else if (strcmp(c->expected_verdict, "unverified") == 0) {
        exp_target = ISP_EVAL_OUTCOME_INCONCLUSIVE;
    } else {
        exp_target = ISP_EVAL_OUTCOME_WORSE;
    }
    QA_CHECK(ctx, res->target_outcome == exp_target, "%s: target_outcome=%s expected %s", c->case_id,
             isp_eval_outcome_name(res->target_outcome), isp_eval_outcome_name(exp_target));
    QA_CHECK(ctx, res->side_effect_status == c->expected_side_effect, "%s: side_effect=%s expected %s",
             c->case_id, isp_eval_side_effect_name(res->side_effect_status),
             isp_eval_side_effect_name(c->expected_side_effect));
    QA_CHECK(ctx, res->side_effect_note[0] != '\0', "%s: empty side_effect_note", c->case_id);
    if (c->variant == QA_VARIANT_UNVERIFIED_NEGATIVE) {
        QA_CHECK(ctx, res->metric_count == 7u, "%s: ALSC unverified result should carry fixed 7 metrics, got %lu",
                 c->case_id, (unsigned long)res->metric_count);
        QA_CHECK(ctx, qa_reason_matches(c->expected_verdict_reason, res->verdict_reason),
                 "%s: unverified reason='%s' does not match expected saturation pattern '%s'", c->case_id,
                 res->verdict_reason, c->expected_verdict_reason);
        QA_CHECK(ctx, res->side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED,
                 "%s: unverified saturation side_effect=%s expected unmeasured", c->case_id,
                 isp_eval_side_effect_name(res->side_effect_status));
        QA_CHECK(ctx, qa_str_contains(res->side_effect_note, "not measured") &&
                         qa_str_contains(res->side_effect_note, "saturated_roi:"),
                 "%s: unverified saturation side_effect_note='%s' should explain not measured saturated_roi",
                 c->case_id, res->side_effect_note);
        for (i = 0; i < res->metric_count && i < ISP_EVAL_MAX_METRICS; ++i) {
            const isp_eval_metric_result *mr = &res->metrics[i];
            QA_CHECK(ctx, !mr->valid, "%s: saturated guard metric %s must be invalid", c->case_id, mr->id);
            QA_CHECK(ctx, qa_reason_matches(c->expected_verdict_reason, mr->invalid_reason) &&
                             strcmp(mr->invalid_reason, res->verdict_reason) == 0,
                     "%s: saturated guard metric %s invalid_reason='%s' expected same saturation reason", c->case_id,
                     mr->id, mr->invalid_reason);
        }
    }
    derive_finalize(res->target_outcome, res->side_effect_status, &derived_verdict, &derived_reason);
    if (derived_verdict == ISP_EVAL_VERDICT_UNVERIFIED) {
        int reason_ok = res->verdict_reason[0] != '\0';
        if (strcmp(derived_reason, "side_effect_not_measured") == 0) {
            reason_ok = strcmp(res->verdict_reason, derived_reason) == 0;
        }
        /* contract §4.2 rules 3/4 allow preserving an explicit unverified reason */
        QA_CHECK(ctx, res->verdict == derived_verdict && reason_ok,
                 "%s: finalize mismatch: verdict=%s reason='%s', derived %s/'%s' or explicit reason",
                 c->case_id, isp_eval_verdict_name(res->verdict), res->verdict_reason,
                 isp_eval_verdict_name(derived_verdict), derived_reason);
    } else {
        QA_CHECK(ctx, res->verdict == derived_verdict && strcmp(res->verdict_reason, derived_reason) == 0,
                 "%s: finalize mismatch: verdict=%s reason='%s', derived %s/'%s'", c->case_id,
                 isp_eval_verdict_name(res->verdict), res->verdict_reason,
                 isp_eval_verdict_name(derived_verdict), derived_reason);
    }
}

static void verify_case_result(qa_ctx *ctx, const qa_case_expect *c, const isp_eval_manifest *m,
                               const isp_eval_module_result *res, isp_eval_status st, const isp_eval_error *err)
{
    QA_CHECK(ctx, st == ISP_EVAL_OK, "%s: evaluator returned hard error %s: %s", c->case_id,
             isp_eval_status_name(st), err->message);
    if (st != ISP_EVAL_OK) {
        return;
    }
    QA_CHECK(ctx, strcmp(isp_eval_verdict_name(res->verdict), c->expected_verdict) == 0,
             "%s: verdict=%s expected=%s (reason='%s' side=%s)", c->case_id, isp_eval_verdict_name(res->verdict),
             c->expected_verdict, res->verdict_reason, isp_eval_side_effect_name(res->side_effect_status));
    QA_CHECK(ctx, qa_reason_matches(c->expected_verdict_reason, res->verdict_reason),
             "%s: verdict_reason='%s' expected='%s'", c->case_id, res->verdict_reason,
             c->expected_verdict_reason);
    verify_result_model(ctx, c, res);
    if (strcmp(isp_eval_verdict_name(res->verdict), c->expected_verdict) != 0 ||
        !qa_reason_matches(c->expected_verdict_reason, res->verdict_reason) ||
        res->side_effect_status != c->expected_side_effect) {
        size_t i;
        (void)printf("  DIAG %s: target_outcome=%s verdict=%s reason=%s side=%s\n", c->case_id,
                     isp_eval_outcome_name(res->target_outcome), isp_eval_verdict_name(res->verdict),
                     res->verdict_reason, isp_eval_side_effect_name(res->side_effect_status));
        (void)printf("  DIAG %s: side_effect_note=%s\n", c->case_id, res->side_effect_note);
        for (i = 0; i < res->metric_count; ++i) {
            const isp_eval_metric_result *mr = &res->metrics[i];
            (void)printf("  DIAG %s: metric %s role=%s valid=%d a=%.6g b=%.6g delta=%.6g reason=%s\n",
                         c->case_id, mr->id, isp_eval_metric_role_name(mr->role), (int)mr->valid, mr->a_value,
                         mr->b_value, isp_eval_metric_delta(mr), mr->invalid_reason);
        }
    }
    (void)m;
}

static void run_negative_switch(qa_ctx *ctx, const qa_case_expect *c, const isp_eval_manifest *m,
                                isp_eval_source **arm_a, isp_eval_source **arm_b,
                                isp_eval_source *refs[ISP_EVAL_REF_KIND_COUNT])
{
    isp_eval_manifest m2 = *m;
    isp_eval_eval_input input;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    m2.switch_confirmed = false;
    memset(&input, 0, sizeof(input));
    input.manifest = &m2;
    input.arm_a = *arm_a;
    input.arm_b = *arm_b;
    memcpy(input.refs, refs, sizeof(input.refs));
    isp_eval_module_result_init(&res, c->module);
    isp_eval_error_clear(&err);
    st = call_evaluator_kind(c->kind, &input, &res, &err);
    QA_CHECK(ctx, st == ISP_EVAL_OK, "%s[neg switch]: status=%s expected ISP_EVAL_OK", c->case_id,
             isp_eval_status_name(st));
    QA_CHECK(ctx, res.verdict == ISP_EVAL_VERDICT_UNVERIFIED, "%s[neg switch]: verdict=%s expected unverified",
             c->case_id, isp_eval_verdict_name(res.verdict));
    QA_CHECK(ctx, result_reason_contains(&res, "switch_not_confirmed"), "%s[neg switch]: reason lacks switch_not_confirmed (got '%s')",
             c->case_id, res.verdict_reason);
}

static void run_negative_sequence(qa_ctx *ctx, const qa_case_expect *c, const isp_eval_manifest *m,
                                  isp_eval_source **arm_a, isp_eval_source **arm_b,
                                  isp_eval_source *refs[ISP_EVAL_REF_KIND_COUNT])
{
    isp_eval_manifest m2 = *m;
    isp_eval_eval_input input;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    m2.start_frame = m->arm_a.frames + 1u;
    m2.frame_count = 1u;
    m2.warmup_frames = 0u;
    memset(&input, 0, sizeof(input));
    input.manifest = &m2;
    input.arm_a = *arm_a;
    input.arm_b = *arm_b;
    memcpy(input.refs, refs, sizeof(input.refs));
    isp_eval_module_result_init(&res, c->module);
    isp_eval_error_clear(&err);
    st = call_evaluator_kind(c->kind, &input, &res, &err);
    QA_CHECK(ctx, st == ISP_EVAL_OK, "%s[neg sequence]: status=%s expected ISP_EVAL_OK", c->case_id,
             isp_eval_status_name(st));
    QA_CHECK(ctx, res.verdict == ISP_EVAL_VERDICT_UNVERIFIED, "%s[neg sequence]: verdict=%s expected unverified",
             c->case_id, isp_eval_verdict_name(res.verdict));
    QA_CHECK(ctx, result_reason_contains(&res, "sequence_out_of_range"),
             "%s[neg sequence]: reason lacks sequence_out_of_range (got '%s')", c->case_id, res.verdict_reason);
}

static void remove_roi(isp_eval_manifest *m, const char *name)
{
    size_t i, j;
    for (i = 0; i < m->roi_count; ++i) {
        if (strcmp(m->rois[i].name, name) == 0) {
            for (j = i + 1; j < m->roi_count; ++j) {
                m->rois[j - 1] = m->rois[j];
            }
            --m->roi_count;
            return;
        }
    }
}

static void run_negative_missing_guard(qa_ctx *ctx, const qa_case_expect *c, const isp_eval_manifest *m,
                                       isp_eval_source **arm_a, isp_eval_source **arm_b,
                                       isp_eval_source *refs[ISP_EVAL_REF_KIND_COUNT])
{
    isp_eval_manifest m2 = *m;
    isp_eval_eval_input input;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    remove_roi(&m2, "moving");
    memset(&input, 0, sizeof(input));
    input.manifest = &m2;
    input.arm_a = *arm_a;
    input.arm_b = *arm_b;
    memcpy(input.refs, refs, sizeof(input.refs));
    isp_eval_module_result_init(&res, c->module);
    isp_eval_error_clear(&err);
    st = call_evaluator_kind(c->kind, &input, &res, &err);
    QA_CHECK(ctx, st == ISP_EVAL_OK, "%s[neg missing guard]: status=%s expected ISP_EVAL_OK", c->case_id,
             isp_eval_status_name(st));
    QA_CHECK(ctx, res.verdict == ISP_EVAL_VERDICT_UNVERIFIED,
             "%s[neg missing guard]: verdict=%s expected unverified (target improves but side effect unmeasured)",
             c->case_id, isp_eval_verdict_name(res.verdict));
    QA_CHECK(ctx, res.side_effect_status == ISP_EVAL_SIDE_EFFECT_UNMEASURED,
             "%s[neg missing guard]: side_effect=%s expected unmeasured", c->case_id,
             isp_eval_side_effect_name(res.side_effect_status));
    QA_CHECK(ctx, strcmp(res.verdict_reason, "side_effect_not_measured") == 0 ||
                     result_reason_contains(&res, "missing_roi:guard"),
             "%s[neg missing guard]: verdict_reason='%s' expected side_effect_not_measured", c->case_id,
             res.verdict_reason);
}

static void run_negative_missing_primary(qa_ctx *ctx, const qa_case_expect *c, const isp_eval_manifest *m,
                                         isp_eval_source **arm_a, isp_eval_source **arm_b,
                                         isp_eval_source *refs[ISP_EVAL_REF_KIND_COUNT])
{
    isp_eval_manifest m2 = *m;
    isp_eval_eval_input input;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    remove_roi(&m2, "wall");
    memset(&input, 0, sizeof(input));
    input.manifest = &m2;
    input.arm_a = *arm_a;
    input.arm_b = *arm_b;
    memcpy(input.refs, refs, sizeof(input.refs));
    isp_eval_module_result_init(&res, c->module);
    isp_eval_error_clear(&err);
    st = call_evaluator_kind(c->kind, &input, &res, &err);
    QA_CHECK(ctx, st == ISP_EVAL_OK, "%s[neg missing primary]: status=%s expected ISP_EVAL_OK", c->case_id,
             isp_eval_status_name(st));
    QA_CHECK(ctx, res.verdict == ISP_EVAL_VERDICT_UNVERIFIED,
             "%s[neg missing primary]: verdict=%s expected unverified", c->case_id,
             isp_eval_verdict_name(res.verdict));
    QA_CHECK(ctx, result_reason_contains(&res, "missing_primary_roi") ||
                     result_reason_contains(&res, "missing_roi"),
             "%s[neg missing primary]: reason lacks missing_primary_roi (got '%s')", c->case_id,
             res.verdict_reason);
}

static void run_negative_missing_roi_named(qa_ctx *ctx, const qa_case_expect *c, const isp_eval_manifest *m,
                                           const char *roi_name, isp_eval_source **arm_a, isp_eval_source **arm_b,
                                           isp_eval_source *refs[ISP_EVAL_REF_KIND_COUNT])
{
    isp_eval_manifest m2 = *m;
    isp_eval_eval_input input;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    char expected[128];
    remove_roi(&m2, roi_name);
    memset(&input, 0, sizeof(input));
    input.manifest = &m2;
    input.arm_a = *arm_a;
    input.arm_b = *arm_b;
    memcpy(input.refs, refs, sizeof(input.refs));
    isp_eval_module_result_init(&res, c->module);
    isp_eval_error_clear(&err);
    st = call_evaluator_kind(c->kind, &input, &res, &err);
    QA_CHECK(ctx, st == ISP_EVAL_OK, "%s[neg missing ROI %s]: status=%s expected ISP_EVAL_OK", c->case_id,
             roi_name, isp_eval_status_name(st));
    QA_CHECK(ctx, res.verdict == ISP_EVAL_VERDICT_UNVERIFIED,
             "%s[neg missing ROI %s]: verdict=%s expected unverified", c->case_id, roi_name,
             isp_eval_verdict_name(res.verdict));
    (void)snprintf(expected, sizeof(expected), "missing_roi:%s", roi_name);
    QA_CHECK(ctx, result_reason_contains(&res, expected),
             "%s[neg missing ROI %s]: reason lacks %s (got '%s')", c->case_id, roi_name, expected,
             res.verdict_reason);
}

static void run_negative_ref(qa_ctx *ctx, const qa_case_expect *c, const isp_eval_manifest *m,
                             isp_eval_ref_kind kind, int make_invalid, isp_eval_source **arm_a,
                             isp_eval_source **arm_b, isp_eval_source *refs[ISP_EVAL_REF_KIND_COUNT])
{
    isp_eval_manifest m2 = *m;
    isp_eval_eval_input input;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    const char *needle;
    if (make_invalid) {
        m2.refs[kind].present = true;
        m2.refs[kind].valid = false;
        (void)snprintf(m2.refs[kind].invalid_reason, sizeof(m2.refs[kind].invalid_reason),
                       "qa negative: reference invalid");
        needle = "invalid_reference:";
    } else {
        memset(&m2.refs[kind], 0, sizeof(m2.refs[kind]));
        needle = "missing_reference:";
    }
    memset(&input, 0, sizeof(input));
    input.manifest = &m2;
    input.arm_a = *arm_a;
    input.arm_b = *arm_b;
    memcpy(input.refs, refs, sizeof(input.refs));
    input.refs[kind] = NULL;
    isp_eval_module_result_init(&res, c->module);
    isp_eval_error_clear(&err);
    st = call_evaluator_kind(c->kind, &input, &res, &err);
    QA_CHECK(ctx, st == ISP_EVAL_OK, "%s[neg ref %d]: status=%s expected ISP_EVAL_OK", c->case_id, (int)kind,
             isp_eval_status_name(st));
    QA_CHECK(ctx, res.verdict == ISP_EVAL_VERDICT_UNVERIFIED,
             "%s[neg ref %d]: verdict=%s expected unverified", c->case_id, (int)kind,
             isp_eval_verdict_name(res.verdict));
    QA_CHECK(ctx, result_reason_contains(&res, needle),
             "%s[neg ref %d]: reason lacks %s (got '%s')", c->case_id, (int)kind, needle, res.verdict_reason);
}

/*
 * Contract §3 CCM requires a primary ROI named "chart"; docs/ccm.md §5.4
 * returns "missing_roi:chart" when the chart name is absent while the core
 * pair reader still accepts the case. Renaming chart (instead of deleting the
 * only primary ROI) exercises the module check rather than pair_reader_open's
 * missing_roi / missing_primary_roi rejection.
 */
static void run_negative_missing_chart_roi(qa_ctx *ctx, const qa_case_expect *c, const isp_eval_manifest *m,
                                           isp_eval_source **arm_a, isp_eval_source **arm_b,
                                           isp_eval_source *refs[ISP_EVAL_REF_KIND_COUNT])
{
    isp_eval_manifest m2 = *m;
    isp_eval_eval_input input;
    isp_eval_module_result res;
    isp_eval_error err;
    isp_eval_status st;
    size_t i;
    int renamed = 0;
    for (i = 0; i < m2.roi_count; ++i) {
        if (strcmp(m2.rois[i].name, "chart") == 0) {
            (void)snprintf(m2.rois[i].name, sizeof(m2.rois[i].name), "other_primary");
            renamed = 1;
            break;
        }
    }
    QA_CHECK(ctx, renamed, "%s[neg missing chart ROI]: manifest lacks chart ROI to rename", c->case_id);
    memset(&input, 0, sizeof(input));
    input.manifest = &m2;
    input.arm_a = *arm_a;
    input.arm_b = *arm_b;
    memcpy(input.refs, refs, sizeof(input.refs));
    isp_eval_module_result_init(&res, c->module);
    isp_eval_error_clear(&err);
    st = call_evaluator_kind(c->kind, &input, &res, &err);
    QA_CHECK(ctx, st == ISP_EVAL_OK, "%s[neg missing chart ROI]: status=%s expected ISP_EVAL_OK", c->case_id,
             isp_eval_status_name(st));
    QA_CHECK(ctx, res.verdict == ISP_EVAL_VERDICT_UNVERIFIED,
             "%s[neg missing chart ROI]: verdict=%s expected unverified", c->case_id,
             isp_eval_verdict_name(res.verdict));
    QA_CHECK(ctx, result_reason_contains(&res, "missing_roi:chart"),
             "%s[neg missing chart ROI]: reason lacks missing_roi:chart (got '%s')", c->case_id,
             res.verdict_reason);
}

static const qa_case_expect *base_case_for_group(const char *group)
{
    if (strcmp(group, "3dnr") == 0) return qa_find_case("synthetic_3dnr");
    if (strcmp(group, "hdrwdr") == 0) return qa_find_case("synthetic_hdr");
    if (strcmp(group, "alsc") == 0) return qa_find_case("synthetic_alsc");
    if (strcmp(group, "ccm") == 0) return qa_find_case("synthetic_ccm");
    if (strcmp(group, "demosaic") == 0) return qa_find_case("synthetic_demosaic");
    return NULL;
}

static void run_group_negatives(qa_ctx *ctx, const char *group, const char *samples_dir)
{
    const qa_case_expect *c = base_case_for_group(group);
    char case_dir[1024];
    char manifest_path[1200];
    isp_eval_manifest m;
    isp_eval_error err;
    isp_eval_status st;
    isp_eval_source *arm_a = NULL, *arm_b = NULL;
    isp_eval_source *refs[ISP_EVAL_REF_KIND_COUNT];
    int ok = 0;

    if (c == NULL) {
        return;
    }
    if (qa_path_join(case_dir, sizeof(case_dir), samples_dir, c->case_id) != 0 ||
        qa_path_join(manifest_path, sizeof(manifest_path), case_dir, "manifest.ini") != 0) {
        QA_CHECK(ctx, 0, "%s: negative manifest path too long", c->case_id);
        return;
    }
    memset(&m, 0, sizeof(m));
    isp_eval_error_clear(&err);
    st = isp_eval_manifest_load_file(manifest_path, &m, &err);
    QA_CHECK(ctx, st == ISP_EVAL_OK, "%s: negative base manifest load failed: %s", c->case_id, err.message);
    if (st != ISP_EVAL_OK) {
        return;
    }
    load_sources(ctx, c, &m, &arm_a, &arm_b, refs, &ok);
    if (!ok) {
        close_sources(&arm_a, &arm_b, refs);
        return;
    }
    run_negative_switch(ctx, c, &m, &arm_a, &arm_b, refs);
    if (strcmp(group, "3dnr") == 0) {
        run_negative_sequence(ctx, c, &m, &arm_a, &arm_b, refs);
        run_negative_missing_guard(ctx, c, &m, &arm_a, &arm_b, refs);
        run_negative_missing_primary(ctx, c, &m, &arm_a, &arm_b, refs);
    } else if (strcmp(group, "hdrwdr") == 0) {
        run_negative_sequence(ctx, c, &m, &arm_a, &arm_b, refs);
        run_negative_missing_roi_named(ctx, c, &m, "bright", &arm_a, &arm_b, refs);
    } else if (strcmp(group, "alsc") == 0) {
        run_negative_sequence(ctx, c, &m, &arm_a, &arm_b, refs);
        run_negative_missing_roi_named(ctx, c, &m, "corner_br", &arm_a, &arm_b, refs);
    } else if (strcmp(group, "ccm") == 0) {
        run_negative_sequence(ctx, c, &m, &arm_a, &arm_b, refs);
        run_negative_ref(ctx, c, &m, ISP_EVAL_REF_COLOR_CHART, 0, &arm_a, &arm_b, refs);
        run_negative_ref(ctx, c, &m, ISP_EVAL_REF_COLOR_CHART, 1, &arm_a, &arm_b, refs);
        run_negative_missing_chart_roi(ctx, c, &m, &arm_a, &arm_b, refs);
    } else if (strcmp(group, "demosaic") == 0) {
        run_negative_sequence(ctx, c, &m, &arm_a, &arm_b, refs);
        run_negative_ref(ctx, c, &m, ISP_EVAL_REF_FULL_COLOR, 0, &arm_a, &arm_b, refs);
    }
    close_sources(&arm_a, &arm_b, refs);
}

int qa_run_chain(const char *module_group, const char *synth_exe, const char *work_dir)
{
    qa_ctx ctx;
    char synth_abs[1200];
    char work_abs[1200];
    char mode[64];
    char samples[1024];
    char err[512];
    const qa_case_expect *cases;
    size_t total = 0, i;
    int ran_any = 0;

    (void)snprintf(mode, sizeof(mode), "chain.%s", module_group != NULL ? module_group : "unknown");
    qa_ctx_init(&ctx, mode);
    if (module_group == NULL || !group_available(module_group)) {
        (void)printf("UNRUN: qa.chain.%s: target evaluator not present in this build (not executed, not passed)\n",
                     module_group != NULL ? module_group : "unknown");
        return QA_SKIP_RETURN_CODE;
    }
    if (qa_make_absolute(synth_exe, synth_abs, sizeof(synth_abs)) != 0 ||
        qa_make_absolute(work_dir, work_abs, sizeof(work_abs)) != 0) {
        QA_CHECK(&ctx, 0, "cannot resolve synth/work paths to absolute paths");
        return qa_ctx_finish(&ctx);
    }
    if (qa_path_join(samples, sizeof(samples), work_abs, "synth_out") != 0) {
        QA_CHECK(&ctx, 0, "work dir path too long: %s", work_dir);
        return qa_ctx_finish(&ctx);
    }
    err[0] = '\0';
    if (qa_generate_samples(synth_abs, samples, err, sizeof(err)) != 0) {
        QA_CHECK(&ctx, 0, "synth generator failed: %s", err);
        return qa_ctx_finish(&ctx);
    }
    cases = qa_cases(&total);
    for (i = 0; i < total; ++i) {
        const qa_case_expect *c = &cases[i];
        char case_dir[1024];
        char case_manifest[1200];
        isp_eval_manifest m;
        isp_eval_error err_eval;
        isp_eval_status st;
        isp_eval_source *arm_a = NULL, *arm_b = NULL;
        isp_eval_source *refs[ISP_EVAL_REF_KIND_COUNT];
        isp_eval_eval_input input;
        isp_eval_module_result res;
        int ok = 0;
        int before;
        if (!kind_matches_group(c->kind, module_group)) {
            continue;
        }
        ++ran_any;
        before = ctx.failures;
        if (qa_path_join(case_dir, sizeof(case_dir), samples, c->case_id) != 0 ||
            qa_path_join(case_manifest, sizeof(case_manifest), case_dir, "manifest.ini") != 0) {
            QA_CHECK(&ctx, 0, "%s: manifest path too long", c->case_id);
            continue;
        }
        memset(&m, 0, sizeof(m));
        isp_eval_error_clear(&err_eval);
        st = isp_eval_manifest_load_file(case_manifest, &m, &err_eval);
        QA_CHECK(&ctx, st == ISP_EVAL_OK, "%s: manifest load failed: %s", c->case_id, err_eval.message);
        if (st != ISP_EVAL_OK) {
            continue;
        }
        load_sources(&ctx, c, &m, &arm_a, &arm_b, refs, &ok);
        if (!ok) {
            close_sources(&arm_a, &arm_b, refs);
            continue;
        }
        memset(&input, 0, sizeof(input));
        input.manifest = &m;
        input.arm_a = arm_a;
        input.arm_b = arm_b;
        memcpy(input.refs, refs, sizeof(input.refs));
        isp_eval_module_result_init(&res, m.module);
        isp_eval_error_clear(&err_eval);
        st = call_evaluator_kind(c->kind, &input, &res, &err_eval);
        verify_case_result(&ctx, c, &m, &res, st, &err_eval);
        (void)printf("%s %s: verdict=%s reason=%s side=%s (failures so far: %d)\n",
                     ctx.failures == before ? "OK" : "FAIL", c->case_id, isp_eval_verdict_name(res.verdict),
                     res.verdict_reason, isp_eval_side_effect_name(res.side_effect_status), ctx.failures);
        close_sources(&arm_a, &arm_b, refs);
    }
    if (!ran_any) {
        QA_CHECK(&ctx, 0, "no cases matched module group '%s'", module_group);
    }
    run_group_negatives(&ctx, module_group, samples);
    return qa_ctx_finish(&ctx);
}
