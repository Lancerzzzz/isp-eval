#include "qa_expected.h"

#include <stdio.h>
#include <string.h>

#define QA_REASON_IMPROVED "target_improved"
#define QA_REASON_IMPROVED_COST "target_improved_with_side_effect_cost"
#define QA_REASON_NOCHANGE "target_no_significant_change"
#define QA_REASON_WORSE "target_outcome_worse"

static const qa_roi_expect g_rois_3dnr[] = {
    {"wall", 0u, 0u, 40u, 48u, ISP_EVAL_ROI_PRIMARY},
    {"moving", 40u, 0u, 24u, 48u, ISP_EVAL_ROI_GUARD},
};

static const qa_roi_expect g_rois_hdr[] = {
    {"bright", 8u, 8u, 48u, 24u, ISP_EVAL_ROI_PRIMARY},
    {"dark", 8u, 36u, 80u, 22u, ISP_EVAL_ROI_PRIMARY},
    {"halo", 56u, 8u, 24u, 24u, ISP_EVAL_ROI_GUARD},
};

static const qa_roi_expect g_rois_wdr[] = {
    {"bright", 8u, 6u, 56u, 24u, ISP_EVAL_ROI_PRIMARY},
    {"dark", 8u, 38u, 80u, 20u, ISP_EVAL_ROI_PRIMARY},
    {"halo", 64u, 6u, 24u, 24u, ISP_EVAL_ROI_GUARD},
};

static const qa_roi_expect g_rois_alsc[] = {
    {"center", 40u, 26u, 16u, 12u, ISP_EVAL_ROI_PRIMARY},
    {"corner_tl", 4u, 4u, 16u, 12u, ISP_EVAL_ROI_PRIMARY},
    {"corner_tr", 76u, 4u, 16u, 12u, ISP_EVAL_ROI_PRIMARY},
    {"corner_bl", 4u, 48u, 16u, 12u, ISP_EVAL_ROI_PRIMARY},
    {"corner_br", 76u, 48u, 16u, 12u, ISP_EVAL_ROI_PRIMARY},
};

static const qa_roi_expect g_rois_ccm[] = {
    {"chart", 0u, 0u, 96u, 64u, ISP_EVAL_ROI_PRIMARY},
};

static const qa_roi_expect g_rois_demosaic[] = {
    {"edges", 8u, 8u, 48u, 40u, ISP_EVAL_ROI_PRIMARY},
    {"fine_lines", 60u, 8u, 28u, 40u, ISP_EVAL_ROI_GUARD},
};

static const qa_ref_expect g_ref_ccm[] = {
    {ISP_EVAL_REF_COLOR_CHART, ISP_EVAL_PIX_RGB24, 96u, 64u, 6u, 4u, 2u},
};

static const qa_ref_expect g_ref_demosaic[] = {
    {ISP_EVAL_REF_FULL_COLOR, ISP_EVAL_PIX_RGB24, 96u, 64u, 0u, 0u, 0u},
};

#define QA_NV12_96(rois)                                                                             \
    96u, 64u, 1u, 0u, 1u, 0u, 96u, 96u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, NULL, 0u, rois, \
        sizeof(rois) / sizeof((rois)[0])

#define QA_NV12_64(rois)                                                                             \
    64u, 48u, 6u, 1u, 4u, 1u, 64u, 64u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709, NULL, 0u, rois, \
        sizeof(rois) / sizeof((rois)[0])

#define QA_PPM_96(refs, rois)                                                                         \
    96u, 64u, 1u, 0u, 1u, 0u, 288u, 0u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_RGB, refs,                 \
        sizeof(refs) / sizeof((refs)[0]), rois, sizeof(rois) / sizeof((rois)[0])

static const qa_case_expect g_cases[QA_CASE_COUNT] = {
    /* -------------------------------- 3DNR -------------------------------- */
    {
        "synthetic_3dnr", "3dnr", ISP_EVAL_MODULE_3DNR, QA_KIND_3DNR, QA_VARIANT_POSITIVE,
        "positive", "improved", QA_REASON_IMPROVED, ISP_EVAL_SIDE_EFFECT_CLEAN,
        ISP_EVAL_PIX_NV12, "nv12", QA_NV12_64(g_rois_3dnr),
    },
    {
        "synthetic_3dnr_ghost", "3dnr", ISP_EVAL_MODULE_3DNR, QA_KIND_3DNR, QA_VARIANT_SIDE_EFFECT,
        "side_effect_counterexample", "improved_with_cost", QA_REASON_IMPROVED_COST, ISP_EVAL_SIDE_EFFECT_COST,
        ISP_EVAL_PIX_NV12, "nv12", QA_NV12_64(g_rois_3dnr),
    },
    {
        "synthetic_3dnr_nochange", "3dnr", ISP_EVAL_MODULE_3DNR, QA_KIND_3DNR, QA_VARIANT_NOCHANGE,
        "nochange_counterexample", "no_significant_change", QA_REASON_NOCHANGE, ISP_EVAL_SIDE_EFFECT_CLEAN,
        ISP_EVAL_PIX_NV12, "nv12", QA_NV12_64(g_rois_3dnr),
    },
    /* -------------------------------- HDR --------------------------------- */
    {
        "synthetic_hdr", "hdr", ISP_EVAL_MODULE_HDR, QA_KIND_HDR, QA_VARIANT_POSITIVE,
        "positive", "improved", QA_REASON_IMPROVED, ISP_EVAL_SIDE_EFFECT_CLEAN,
        ISP_EVAL_PIX_NV12, "nv12", QA_NV12_96(g_rois_hdr),
    },
    {
        "synthetic_hdr_sidefx", "hdr", ISP_EVAL_MODULE_HDR, QA_KIND_HDR, QA_VARIANT_SIDE_EFFECT,
        "side_effect_counterexample", "improved_with_cost", QA_REASON_IMPROVED_COST, ISP_EVAL_SIDE_EFFECT_COST,
        ISP_EVAL_PIX_NV12, "nv12", QA_NV12_96(g_rois_hdr),
    },
    {
        "synthetic_hdr_nochange", "hdr", ISP_EVAL_MODULE_HDR, QA_KIND_HDR, QA_VARIANT_NOCHANGE,
        "nochange_counterexample", "no_significant_change", QA_REASON_NOCHANGE, ISP_EVAL_SIDE_EFFECT_CLEAN,
        ISP_EVAL_PIX_NV12, "nv12", QA_NV12_96(g_rois_hdr),
    },
    /* -------------------------------- WDR --------------------------------- */
    {
        "synthetic_wdr", "wdr", ISP_EVAL_MODULE_WDR, QA_KIND_WDR, QA_VARIANT_POSITIVE,
        "positive", "improved", QA_REASON_IMPROVED, ISP_EVAL_SIDE_EFFECT_CLEAN,
        ISP_EVAL_PIX_NV12, "nv12", QA_NV12_96(g_rois_wdr),
    },
    {
        "synthetic_wdr_halo", "wdr", ISP_EVAL_MODULE_WDR, QA_KIND_WDR, QA_VARIANT_SIDE_EFFECT,
        "side_effect_counterexample", "improved_with_cost", QA_REASON_IMPROVED_COST, ISP_EVAL_SIDE_EFFECT_COST,
        ISP_EVAL_PIX_NV12, "nv12", QA_NV12_96(g_rois_wdr),
    },
    {
        "synthetic_wdr_nochange", "wdr", ISP_EVAL_MODULE_WDR, QA_KIND_WDR, QA_VARIANT_NOCHANGE,
        "nochange_counterexample", "no_significant_change", QA_REASON_NOCHANGE, ISP_EVAL_SIDE_EFFECT_CLEAN,
        ISP_EVAL_PIX_NV12, "nv12", QA_NV12_96(g_rois_wdr),
    },
    /* -------------------------------- ALSC -------------------------------- */
    {
        "synthetic_alsc", "alsc", ISP_EVAL_MODULE_ALSC, QA_KIND_ALSC, QA_VARIANT_POSITIVE,
        "positive", "improved", QA_REASON_IMPROVED, ISP_EVAL_SIDE_EFFECT_CLEAN,
        ISP_EVAL_PIX_NV12, "nv12", QA_NV12_96(g_rois_alsc),
    },
    {
        "synthetic_alsc_overcorr", "alsc", ISP_EVAL_MODULE_ALSC, QA_KIND_ALSC, QA_VARIANT_SIDE_EFFECT,
        "side_effect_counterexample", "worse", QA_REASON_WORSE, ISP_EVAL_SIDE_EFFECT_COST,
        ISP_EVAL_PIX_NV12, "nv12", QA_NV12_96(g_rois_alsc),
    },
    {
        "synthetic_alsc_overcorr_saturated", "alsc", ISP_EVAL_MODULE_ALSC, QA_KIND_ALSC,
        QA_VARIANT_UNVERIFIED_NEGATIVE, "negative_saturation_guard", "unverified",
        "saturated_roi:corner_*:arm_b", ISP_EVAL_SIDE_EFFECT_UNMEASURED,
        ISP_EVAL_PIX_NV12, "nv12", QA_NV12_96(g_rois_alsc),
    },
    {
        "synthetic_alsc_nochange", "alsc", ISP_EVAL_MODULE_ALSC, QA_KIND_ALSC, QA_VARIANT_NOCHANGE,
        "nochange_counterexample", "no_significant_change", QA_REASON_NOCHANGE, ISP_EVAL_SIDE_EFFECT_CLEAN,
        ISP_EVAL_PIX_NV12, "nv12", QA_NV12_96(g_rois_alsc),
    },
    /* -------------------------------- CCM --------------------------------- */
    {
        "synthetic_ccm", "ccm", ISP_EVAL_MODULE_CCM, QA_KIND_CCM, QA_VARIANT_POSITIVE,
        "positive", "improved", QA_REASON_IMPROVED, ISP_EVAL_SIDE_EFFECT_CLEAN,
        ISP_EVAL_PIX_RGB24, "ppm", QA_PPM_96(g_ref_ccm, g_rois_ccm),
    },
    {
        "synthetic_ccm_neutral_cast", "ccm", ISP_EVAL_MODULE_CCM, QA_KIND_CCM, QA_VARIANT_SIDE_EFFECT,
        "side_effect_counterexample", "improved_with_cost", QA_REASON_IMPROVED_COST, ISP_EVAL_SIDE_EFFECT_COST,
        ISP_EVAL_PIX_RGB24, "ppm", QA_PPM_96(g_ref_ccm, g_rois_ccm),
    },
    {
        "synthetic_ccm_nochange", "ccm", ISP_EVAL_MODULE_CCM, QA_KIND_CCM, QA_VARIANT_NOCHANGE,
        "nochange_counterexample", "no_significant_change", QA_REASON_NOCHANGE, ISP_EVAL_SIDE_EFFECT_CLEAN,
        ISP_EVAL_PIX_RGB24, "ppm", QA_PPM_96(g_ref_ccm, g_rois_ccm),
    },
    /* ----------------------------- Demosaic ------------------------------- */
    {
        "synthetic_demosaic", "demosaic", ISP_EVAL_MODULE_DEMOSAIC, QA_KIND_DEMOSAIC, QA_VARIANT_POSITIVE,
        "positive", "improved", QA_REASON_IMPROVED, ISP_EVAL_SIDE_EFFECT_CLEAN,
        ISP_EVAL_PIX_RGB24, "ppm", QA_PPM_96(g_ref_demosaic, g_rois_demosaic),
    },
    {
        "synthetic_demosaic_blur", "demosaic", ISP_EVAL_MODULE_DEMOSAIC, QA_KIND_DEMOSAIC, QA_VARIANT_SIDE_EFFECT,
        "side_effect_counterexample", "improved_with_cost", QA_REASON_IMPROVED_COST, ISP_EVAL_SIDE_EFFECT_COST,
        ISP_EVAL_PIX_RGB24, "ppm", QA_PPM_96(g_ref_demosaic, g_rois_demosaic),
    },
    {
        "synthetic_demosaic_nochange", "demosaic", ISP_EVAL_MODULE_DEMOSAIC, QA_KIND_DEMOSAIC, QA_VARIANT_NOCHANGE,
        "nochange_counterexample", "no_significant_change", QA_REASON_NOCHANGE, ISP_EVAL_SIDE_EFFECT_CLEAN,
        ISP_EVAL_PIX_RGB24, "ppm", QA_PPM_96(g_ref_demosaic, g_rois_demosaic),
    },
};

const qa_case_expect *qa_cases(size_t *count)
{
    if (count != NULL) {
        *count = QA_CASE_COUNT;
    }
    return g_cases;
}

const qa_case_expect *qa_find_case(const char *case_id)
{
    size_t i;
    if (case_id == NULL) {
        return NULL;
    }
    for (i = 0; i < QA_CASE_COUNT; ++i) {
        if (strcmp(g_cases[i].case_id, case_id) == 0) {
            return &g_cases[i];
        }
    }
    return NULL;
}

const char *qa_variant_comment(qa_variant variant)
{
    switch (variant) {
    case QA_VARIANT_POSITIVE:
        return "positive";
    case QA_VARIANT_SIDE_EFFECT:
        return "side_effect_counterexample";
    case QA_VARIANT_NOCHANGE:
        return "nochange_counterexample";
    case QA_VARIANT_UNVERIFIED_NEGATIVE:
        return "negative_saturation_guard";
    default:
        return "unknown";
    }
}

const char *qa_expected_reason_for(const char *verdict, isp_eval_side_effect_status side)
{
    if (verdict == NULL) {
        return "";
    }
    if (strcmp(verdict, "improved") == 0) {
        return side == ISP_EVAL_SIDE_EFFECT_CLEAN ? QA_REASON_IMPROVED : "";
    }
    if (strcmp(verdict, "improved_with_cost") == 0) {
        return side == ISP_EVAL_SIDE_EFFECT_COST ? QA_REASON_IMPROVED_COST : "";
    }
    if (strcmp(verdict, "no_significant_change") == 0) {
        return side == ISP_EVAL_SIDE_EFFECT_COST ? "side_effect_cost_without_target_improvement" : QA_REASON_NOCHANGE;
    }
    if (strcmp(verdict, "worse") == 0) {
        return QA_REASON_WORSE;
    }
    return "";
}

isp_eval_verdict qa_verdict_from_name(const char *name)
{
    if (name == NULL) {
        return ISP_EVAL_VERDICT_UNVERIFIED;
    }
    if (strcmp(name, "improved") == 0) {
        return ISP_EVAL_VERDICT_IMPROVED;
    }
    if (strcmp(name, "no_significant_change") == 0) {
        return ISP_EVAL_VERDICT_NO_SIGNIFICANT_CHANGE;
    }
    if (strcmp(name, "improved_with_cost") == 0) {
        return ISP_EVAL_VERDICT_IMPROVED_WITH_COST;
    }
    if (strcmp(name, "worse") == 0) {
        return ISP_EVAL_VERDICT_WORSE;
    }
    return ISP_EVAL_VERDICT_UNVERIFIED;
}

int qa_reason_matches(const char *expected, const char *actual)
{
    const char *star;
    size_t prefix_len;
    size_t suffix_len;
    if (expected == NULL || actual == NULL) {
        return 0;
    }
    star = strchr(expected, '*');
    if (star == NULL) {
        return strcmp(expected, actual) == 0;
    }
    prefix_len = (size_t)(star - expected);
    if (strncmp(expected, actual, prefix_len) != 0) {
        return 0;
    }
    /* This QA table uses at most one wildcard; allow arbitrary middle text. */
    {
        const char *suffix = star + 1;
        const char *rest = actual + prefix_len;
        suffix_len = strlen(suffix);
        if (strlen(rest) < suffix_len) {
            return 0;
        }
        return strcmp(rest + strlen(rest) - suffix_len, suffix) == 0;
    }
}

int qa_validate_expected_table(char *err, size_t err_size)
{
    size_t i, j;
    size_t per_module[6];
    size_t per_variant[4];
    size_t primary_total = 0;
    size_t guard_total = 0;

    if (QA_CASE_COUNT != 19u) {
        if (err != NULL && err_size > 0) {
            (void)snprintf(err, err_size, "QA_CASE_COUNT must be 19");
        }
        return -1;
    }
    memset(per_module, 0, sizeof(per_module));
    memset(per_variant, 0, sizeof(per_variant));
    for (i = 0; i < QA_CASE_COUNT; ++i) {
        const qa_case_expect *c = &g_cases[i];
        if (c->case_id == NULL || c->case_id[0] == '\0') {
            if (err) (void)snprintf(err, err_size, "case %lu has empty id", (unsigned long)i);
            return -1;
        }
        for (j = i + 1; j < QA_CASE_COUNT; ++j) {
            if (strcmp(c->case_id, g_cases[j].case_id) == 0) {
                if (err) (void)snprintf(err, err_size, "duplicate case id %s", c->case_id);
                return -1;
            }
        }
        if (c->kind < QA_KIND_3DNR || c->kind > QA_KIND_DEMOSAIC) {
            if (err) (void)snprintf(err, err_size, "%s has bad kind", c->case_id);
            return -1;
        }
        ++per_module[(int)c->kind];
        if (c->variant < QA_VARIANT_POSITIVE || c->variant > QA_VARIANT_UNVERIFIED_NEGATIVE) {
            if (err) (void)snprintf(err, err_size, "%s has bad variant", c->case_id);
            return -1;
        }
        ++per_variant[(int)c->variant];
        if (strcmp(c->variant_comment, qa_variant_comment(c->variant)) != 0) {
            if (err) (void)snprintf(err, err_size, "%s variant comment mismatch", c->case_id);
            return -1;
        }
        if (strcmp(c->expected_verdict, "unverified") == 0) {
            if (c->expected_side_effect != ISP_EVAL_SIDE_EFFECT_UNMEASURED ||
                c->expected_verdict_reason == NULL || c->expected_verdict_reason[0] == '\0' ||
                strchr(c->expected_verdict_reason, '*') == NULL) {
                if (err) (void)snprintf(err, err_size, "%s bad unverified expectation", c->case_id);
                return -1;
            }
        } else if (strcmp(c->expected_verdict_reason,
                          qa_expected_reason_for(c->expected_verdict, c->expected_side_effect)) != 0) {
            if (err) (void)snprintf(err, err_size, "%s expected reason/side-effect mismatch", c->case_id);
            return -1;
        }
        if (c->format != ISP_EVAL_PIX_NV12 && c->format != ISP_EVAL_PIX_RGB24) {
            if (err) (void)snprintf(err, err_size, "%s bad format", c->case_id);
            return -1;
        }
        if (c->frame_count < 1u || c->warmup_frames > c->start_frame ||
            c->start_frame + c->frame_count > c->source_frames) {
            if (err) (void)snprintf(err, err_size, "%s invalid sequence bounds", c->case_id);
            return -1;
        }
        if (c->roi_count == 0 || c->roi_count > 8) {
            if (err) (void)snprintf(err, err_size, "%s bad roi_count", c->case_id);
            return -1;
        }
        {
            size_t case_primary = 0;
            for (j = 0; j < c->roi_count; ++j) {
                const qa_roi_expect *r = &c->rois[j];
                if (r->width == 0 || r->height == 0 || r->x + r->width > c->width ||
                    r->y + r->height > c->height) {
                    if (err) (void)snprintf(err, err_size, "%s roi %s out of bounds", c->case_id, r->name);
                    return -1;
                }
                if (r->role == ISP_EVAL_ROI_PRIMARY) {
                    ++case_primary;
                    ++primary_total;
                } else if (r->role == ISP_EVAL_ROI_GUARD) {
                    ++guard_total;
                } else {
                    if (err) (void)snprintf(err, err_size, "%s roi %s bad role", c->case_id, r->name);
                    return -1;
                }
            }
            if (case_primary == 0) {
                if (err) (void)snprintf(err, err_size, "%s has no primary ROI", c->case_id);
                return -1;
            }
        }
    }
    for (i = 0; i < 6; ++i) {
        size_t expected_per_module = i == (size_t)QA_KIND_ALSC ? 4u : 3u;
        if (per_module[i] != expected_per_module) {
            if (err) (void)snprintf(err, err_size, "module kind %lu has %lu cases (expected %lu)", (unsigned long)i,
                                    (unsigned long)per_module[i], (unsigned long)expected_per_module);
            return -1;
        }
    }
    if (per_variant[QA_VARIANT_POSITIVE] != 6u || per_variant[QA_VARIANT_SIDE_EFFECT] != 6u ||
        per_variant[QA_VARIANT_NOCHANGE] != 6u || per_variant[QA_VARIANT_UNVERIFIED_NEGATIVE] != 1u) {
        if (err) (void)snprintf(err, err_size, "variant counts are not 6/6/6/1");
        return -1;
    }
    (void)primary_total;
    (void)guard_total;
    return 0;
}

/* --------------------------- E2E test inventory -------------------------- */

static const char *const g_negative_names[] = {
    "neg_3dnr_switch_unconfirmed",
    "neg_3dnr_missing_guard",
    "neg_3dnr_missing_primary",
    "neg_3dnr_sequence_out_of_range",
    "neg_3dnr_ab_matrix_mismatch",
    "neg_3dnr_roi_out_of_bounds",
    "neg_3dnr_missing_media",
    "neg_3dnr_truncated_media",
    "neg_ccm_missing_reference",
    "neg_ccm_invalid_reference",
    "neg_ccm_missing_ref_media",
    "neg_demosaic_missing_reference",
    "neg_crop_frame_out_of_range",
};

static qa_e2e_case g_e2e[QA_CASE_COUNT + sizeof(g_negative_names) / sizeof(g_negative_names[0])];
static int g_e2e_ready = 0;

static void build_e2e_table(void)
{
    size_t i;
    size_t neg_count = sizeof(g_negative_names) / sizeof(g_negative_names[0]);
    if (g_e2e_ready) {
        return;
    }
    for (i = 0; i < QA_CASE_COUNT; ++i) {
        g_e2e[i].name = g_cases[i].case_id;
        g_e2e[i].base_case_id = g_cases[i].case_id;
    }
    for (i = 0; i < neg_count; ++i) {
        size_t idx = QA_CASE_COUNT + i;
        g_e2e[idx].name = g_negative_names[i];
        if (strstr(g_negative_names[i], "ccm") != NULL) {
            g_e2e[idx].base_case_id = "synthetic_ccm";
        } else if (strstr(g_negative_names[i], "demosaic") != NULL) {
            g_e2e[idx].base_case_id = "synthetic_demosaic";
        } else {
            g_e2e[idx].base_case_id = "synthetic_3dnr";
        }
    }
    g_e2e_ready = 1;
}

const qa_e2e_case *qa_e2e_cases(size_t *count)
{
    build_e2e_table();
    if (count != NULL) {
        *count = QA_CASE_COUNT + sizeof(g_negative_names) / sizeof(g_negative_names[0]);
    }
    return g_e2e;
}

const qa_e2e_case *qa_e2e_find(const char *name)
{
    size_t count = 0;
    const qa_e2e_case *cases = qa_e2e_cases(&count);
    size_t i;
    if (name == NULL) {
        return NULL;
    }
    for (i = 0; i < count; ++i) {
        if (strcmp(cases[i].name, name) == 0) {
            return &cases[i];
        }
    }
    return NULL;
}

int qa_e2e_is_negative(const char *name)
{
    return name != NULL && strncmp(name, "neg_", 4u) == 0;
}
