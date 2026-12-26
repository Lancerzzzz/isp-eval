#include "qa_optics_expected.h"

#include <stdio.h>
#include <string.h>

static const char *const g_modules[5] = {"obc", "lsc", "crosstalk", "false_color", "pfc"};

static const qa_optics_case_expect g_cases[] = {
    {"obc", "synthetic_obc", "improved", "improved", "clean", "target_improved"},
    {"obc", "synthetic_obc_sidefx", "side_effect", "improved_with_cost", "cost",
     "target_improved_with_side_effect_cost"},
    {"obc", "synthetic_obc_nochange", "nochange", "no_significant_change", "clean",
     "target_no_significant_change"},
    {"obc", "synthetic_obc_crushed", "crushed", "worse", "cost", "target_outcome_worse"},

    {"lsc", "synthetic_lsc", "improved", "improved", "clean", "target_improved"},
    {"lsc", "synthetic_lsc_sidefx", "side_effect", "improved_with_cost", "cost",
     "target_improved_with_side_effect_cost"},
    {"lsc", "synthetic_lsc_nochange", "nochange", "no_significant_change", "clean",
     "target_no_significant_change"},

    {"crosstalk", "synthetic_crosstalk", "improved", "improved", "clean", "target_improved"},
    {"crosstalk", "synthetic_crosstalk_sidefx", "side_effect", "improved_with_cost", "cost",
     "target_improved_with_side_effect_cost"},
    {"crosstalk", "synthetic_crosstalk_nochange", "nochange", "no_significant_change", "clean",
     "target_no_significant_change"},

    {"false_color", "synthetic_false_color", "improved", "improved", "clean", "target_improved"},
    {"false_color", "synthetic_false_color_sidefx", "side_effect", "improved_with_cost", "cost",
     "target_improved_with_side_effect_cost"},
    {"false_color", "synthetic_false_color_nochange", "nochange", "no_significant_change", "clean",
     "target_no_significant_change"},

    {"pfc", "synthetic_pfc", "improved", "improved", "clean", "target_improved"},
    {"pfc", "synthetic_pfc_sidefx", "side_effect", "improved_with_cost", "cost",
     "target_improved_with_side_effect_cost"},
    {"pfc", "synthetic_pfc_nochange", "nochange", "no_significant_change", "clean",
     "target_no_significant_change"},
};

static const qa_optics_roi_expect g_rois_obc[] = {
    {"black", 8u, 8u, 40u, 48u, ISP_EVAL_ROI_PRIMARY},
    {"shadows", 56u, 8u, 32u, 48u, ISP_EVAL_ROI_GUARD},
};
static const qa_optics_roi_expect g_rois_lsc[] = {
    {"center", 40u, 26u, 16u, 12u, ISP_EVAL_ROI_PRIMARY},
    {"corner_tl", 4u, 4u, 16u, 12u, ISP_EVAL_ROI_PRIMARY},
    {"corner_tr", 76u, 4u, 16u, 12u, ISP_EVAL_ROI_PRIMARY},
    {"corner_bl", 4u, 48u, 16u, 12u, ISP_EVAL_ROI_PRIMARY},
    {"corner_br", 76u, 48u, 16u, 12u, ISP_EVAL_ROI_PRIMARY},
};
static const qa_optics_roi_expect g_rois_crosstalk[] = {
    {"maze", 8u, 8u, 48u, 48u, ISP_EVAL_ROI_PRIMARY},
    {"texture", 64u, 8u, 24u, 48u, ISP_EVAL_ROI_GUARD},
};
static const qa_optics_roi_expect g_rois_false_color[] = {
    {"neutral_edges", 8u, 8u, 48u, 48u, ISP_EVAL_ROI_PRIMARY},
    {"color_detail", 64u, 8u, 24u, 48u, ISP_EVAL_ROI_GUARD},
};
static const qa_optics_roi_expect g_rois_pfc[] = {
    {"fringe", 8u, 8u, 48u, 48u, ISP_EVAL_ROI_PRIMARY},
    {"purple", 64u, 8u, 24u, 48u, ISP_EVAL_ROI_GUARD},
};

static const qa_optics_metric_expect g_metrics_obc[] = {
    {"obc_black_bias_code", "target", "lower_is_better", "Y code"},
    {"obc_black_mean_luma", "side_effect", "none", "Y code"},
    {"obc_black_undershoot", "side_effect", "lower_is_better", "Y code"},
    {"obc_black_color_cast", "side_effect", "lower_is_better", "chroma code"},
    {"obc_shadow_clip_pct", "side_effect", "lower_is_better", "% pixels"},
    {"obc_shadow_detail_gradient", "side_effect", "higher_is_better", "Y code"},
    {"obc_shadow_mean_luma", "side_effect", "none", "Y code"},
};
static const qa_optics_metric_expect g_metrics_lsc[] = {
    {"lsc_worst_corner_dev_pct", "target", "lower_is_better", "%"},
    {"lsc_worst_dark_corner_pct", "target", "lower_is_better", "%"},
    {"lsc_worst_overcomp_pct", "target", "lower_is_better", "%"},
    {"lsc_corner_color_cast", "side_effect", "lower_is_better", "chroma code"},
    {"lsc_corner_spatial_noise", "side_effect", "lower_is_better", "luma code"},
    {"lsc_center_luma", "side_effect", "none", "luma code"},
    {"lsc_highlight_clip_pct", "side_effect", "lower_is_better", "% pixels"},
};
static const qa_optics_metric_expect g_metrics_crosstalk[] = {
    {"primary_maze_alternation", "target", "lower_is_better", "Y code"},
    {"primary_luma_texture", "side_effect", "none", "Y code"},
    {"primary_mean_luma", "side_effect", "none", "Y code"},
    {"primary_clipped_fraction", "side_effect", "none", "fraction"},
    {"guard_texture_detail", "side_effect", "higher_is_better", "Y code"},
    {"guard_mean_luma", "side_effect", "none", "Y code"},
    {"guard_chroma_saturation", "side_effect", "higher_is_better", "C code"},
    {"guard_chroma_saturation_floor", "side_effect", "none", "C code"},
};
static const qa_optics_metric_expect g_metrics_false_color[] = {
    {"primary_false_color", "target", "lower_is_better", "C code"},
    {"primary_luma_edge_strength", "side_effect", "higher_is_better", "Y code"},
    {"primary_mean_luma", "side_effect", "none", "Y code"},
    {"primary_edge_sample_fraction", "side_effect", "none", "fraction"},
    {"guard_color_detail", "side_effect", "higher_is_better", "C code"},
    {"guard_chroma_saturation", "side_effect", "higher_is_better", "C code"},
    {"guard_chroma_saturation_floor", "side_effect", "none", "C code"},
    {"guard_luma_detail", "side_effect", "higher_is_better", "Y code"},
    {"guard_mean_luma", "side_effect", "none", "Y code"},
};
static const qa_optics_metric_expect g_metrics_pfc[] = {
    {"primary_purple_fringe", "target", "lower_is_better", "C code"},
    {"primary_luma_edge_strength", "side_effect", "higher_is_better", "Y code"},
    {"primary_mean_luma", "side_effect", "none", "Y code"},
    {"primary_edge_sample_fraction", "side_effect", "none", "fraction"},
    {"guard_purple_saturation", "side_effect", "higher_is_better", "C code"},
    {"guard_purple_saturation_floor", "side_effect", "none", "C code"},
    {"guard_color_detail", "side_effect", "higher_is_better", "C code"},
    {"guard_luma_detail", "side_effect", "higher_is_better", "Y code"},
    {"guard_mean_luma", "side_effect", "none", "Y code"},
};

static const qa_optics_neg_expect g_negs[] = {
    {"obc", QA_OPTICS_NEG_SWITCH, "switch_unconfirmed", 0, 0, "switch_not_confirmed", NULL, 1, 1, 1},
    {"obc", QA_OPTICS_NEG_MISSING_PRIMARY, "missing_primary", 0, 0, "missing_primary_roi", NULL, 1, 1, 1},
    {"obc", QA_OPTICS_NEG_MISSING_GUARD, "missing_guard", 0, 0, "side_effect_not_measured", "missing_roi:guard", 1, 1, 1},
    {"obc", QA_OPTICS_NEG_TRUNCATED_MEDIA, "truncated_media", 3, 1, NULL, NULL, 0, 0, 0},
    {"obc", QA_OPTICS_NEG_MISSING_MEDIA, "missing_media", 3, 1, NULL, NULL, 0, 0, 0},
    {"obc", QA_OPTICS_NEG_AB_MISMATCH, "ab_matrix_mismatch", 0, 0, "ab_mismatch", NULL, 1, 0, 0},

    {"lsc", QA_OPTICS_NEG_SWITCH, "switch_unconfirmed", 0, 0, "switch_not_confirmed", NULL, 1, 1, 1},
    {"lsc", QA_OPTICS_NEG_MISSING_CORNER_TL, "missing_required_corner_tl", 0, 0, "missing_roi:corner_tl", NULL, 1, 1, 1},
    {"lsc", QA_OPTICS_NEG_TRUNCATED_MEDIA, "truncated_media", 3, 1, NULL, NULL, 0, 0, 0},
    {"lsc", QA_OPTICS_NEG_MISSING_MEDIA, "missing_media", 3, 1, NULL, NULL, 0, 0, 0},
    {"lsc", QA_OPTICS_NEG_AB_MISMATCH, "ab_matrix_mismatch", 0, 0, "ab_mismatch", NULL, 1, 0, 0},

    {"crosstalk", QA_OPTICS_NEG_SWITCH, "switch_unconfirmed", 0, 0, "switch_not_confirmed", NULL, 1, 1, 1},
    {"crosstalk", QA_OPTICS_NEG_MISSING_PRIMARY, "missing_primary", 0, 0, "missing_primary_roi", NULL, 1, 1, 1},
    {"crosstalk", QA_OPTICS_NEG_MISSING_GUARD, "missing_guard", 0, 0, "side_effect_not_measured", "missing_roi:guard", 1, 1, 1},
    {"crosstalk", QA_OPTICS_NEG_TRUNCATED_MEDIA, "truncated_media", 3, 1, NULL, NULL, 0, 0, 0},
    {"crosstalk", QA_OPTICS_NEG_MISSING_MEDIA, "missing_media", 3, 1, NULL, NULL, 0, 0, 0},
    {"crosstalk", QA_OPTICS_NEG_AB_MISMATCH, "ab_matrix_mismatch", 0, 0, "ab_mismatch", NULL, 1, 0, 0},

    {"false_color", QA_OPTICS_NEG_SWITCH, "switch_unconfirmed", 0, 0, "switch_not_confirmed", NULL, 1, 1, 1},
    {"false_color", QA_OPTICS_NEG_MISSING_PRIMARY, "missing_primary", 0, 0, "missing_primary_roi", NULL, 1, 1, 1},
    {"false_color", QA_OPTICS_NEG_MISSING_GUARD, "missing_guard", 0, 0, "side_effect_not_measured", "scene_not_triggered", 1, 1, 1},
    {"false_color", QA_OPTICS_NEG_TRUNCATED_MEDIA, "truncated_media", 3, 1, NULL, NULL, 0, 0, 0},
    {"false_color", QA_OPTICS_NEG_MISSING_MEDIA, "missing_media", 3, 1, NULL, NULL, 0, 0, 0},
    {"false_color", QA_OPTICS_NEG_AB_MISMATCH, "ab_matrix_mismatch", 0, 0, "ab_mismatch", NULL, 1, 0, 0},

    {"pfc", QA_OPTICS_NEG_SWITCH, "switch_unconfirmed", 0, 0, "switch_not_confirmed", NULL, 1, 1, 1},
    {"pfc", QA_OPTICS_NEG_MISSING_PRIMARY, "missing_primary", 0, 0, "missing_primary_roi", NULL, 1, 1, 1},
    {"pfc", QA_OPTICS_NEG_MISSING_GUARD, "missing_guard", 0, 0, "side_effect_not_measured", "scene_not_triggered", 1, 1, 1},
    {"pfc", QA_OPTICS_NEG_TRUNCATED_MEDIA, "truncated_media", 3, 1, NULL, NULL, 0, 0, 0},
    {"pfc", QA_OPTICS_NEG_MISSING_MEDIA, "missing_media", 3, 1, NULL, NULL, 0, 0, 0},
    {"pfc", QA_OPTICS_NEG_AB_MISMATCH, "ab_matrix_mismatch", 0, 0, "ab_mismatch", NULL, 1, 0, 0},
};

const qa_optics_case_expect *qa_optics_cases(size_t *count)
{
    if (count != NULL) {
        *count = sizeof(g_cases) / sizeof(g_cases[0]);
    }
    return g_cases;
}

const qa_optics_case_expect *qa_optics_find_case(const char *case_id)
{
    size_t i;
    if (case_id == NULL) {
        return NULL;
    }
    for (i = 0; i < sizeof(g_cases) / sizeof(g_cases[0]); ++i) {
        if (strcmp(g_cases[i].case_id, case_id) == 0) {
            return &g_cases[i];
        }
    }
    return NULL;
}

const qa_optics_case_expect *qa_optics_find_case_for_module(const char *module, const char *behavior_id)
{
    size_t i;
    if (module == NULL || behavior_id == NULL) {
        return NULL;
    }
    for (i = 0; i < sizeof(g_cases) / sizeof(g_cases[0]); ++i) {
        if (strcmp(g_cases[i].module, module) == 0 && strcmp(g_cases[i].behavior_id, behavior_id) == 0) {
            return &g_cases[i];
        }
    }
    return NULL;
}

size_t qa_optics_module_count(void)
{
    return sizeof(g_modules) / sizeof(g_modules[0]);
}

const char *qa_optics_module_name(size_t index)
{
    return index < sizeof(g_modules) / sizeof(g_modules[0]) ? g_modules[index] : NULL;
}

int qa_optics_module_index(const char *module)
{
    size_t i;
    if (module == NULL) {
        return -1;
    }
    for (i = 0; i < sizeof(g_modules) / sizeof(g_modules[0]); ++i) {
        if (strcmp(g_modules[i], module) == 0) {
            return (int)i;
        }
    }
    return -1;
}

const qa_optics_roi_expect *qa_optics_module_rois(const char *module, size_t *count)
{
    if (count != NULL) {
        *count = 0;
    }
    if (module == NULL) {
        return NULL;
    }
    if (strcmp(module, "obc") == 0) {
        if (count) *count = sizeof(g_rois_obc) / sizeof(g_rois_obc[0]);
        return g_rois_obc;
    }
    if (strcmp(module, "lsc") == 0) {
        if (count) *count = sizeof(g_rois_lsc) / sizeof(g_rois_lsc[0]);
        return g_rois_lsc;
    }
    if (strcmp(module, "crosstalk") == 0) {
        if (count) *count = sizeof(g_rois_crosstalk) / sizeof(g_rois_crosstalk[0]);
        return g_rois_crosstalk;
    }
    if (strcmp(module, "false_color") == 0) {
        if (count) *count = sizeof(g_rois_false_color) / sizeof(g_rois_false_color[0]);
        return g_rois_false_color;
    }
    if (strcmp(module, "pfc") == 0) {
        if (count) *count = sizeof(g_rois_pfc) / sizeof(g_rois_pfc[0]);
        return g_rois_pfc;
    }
    return NULL;
}

const qa_optics_metric_expect *qa_optics_module_metrics(const char *module, size_t *count)
{
    if (count != NULL) {
        *count = 0;
    }
    if (module == NULL) {
        return NULL;
    }
    if (strcmp(module, "obc") == 0) {
        if (count) *count = sizeof(g_metrics_obc) / sizeof(g_metrics_obc[0]);
        return g_metrics_obc;
    }
    if (strcmp(module, "lsc") == 0) {
        if (count) *count = sizeof(g_metrics_lsc) / sizeof(g_metrics_lsc[0]);
        return g_metrics_lsc;
    }
    if (strcmp(module, "crosstalk") == 0) {
        if (count) *count = sizeof(g_metrics_crosstalk) / sizeof(g_metrics_crosstalk[0]);
        return g_metrics_crosstalk;
    }
    if (strcmp(module, "false_color") == 0) {
        if (count) *count = sizeof(g_metrics_false_color) / sizeof(g_metrics_false_color[0]);
        return g_metrics_false_color;
    }
    if (strcmp(module, "pfc") == 0) {
        if (count) *count = sizeof(g_metrics_pfc) / sizeof(g_metrics_pfc[0]);
        return g_metrics_pfc;
    }
    return NULL;
}

const qa_optics_neg_expect *qa_optics_negs(const char *module, size_t *count)
{
    static qa_optics_neg_expect filtered[QA_OPTICS_NEG_COUNT];
    size_t n = 0;
    size_t i;
    if (count != NULL) {
        *count = 0;
    }
    if (module == NULL) {
        return NULL;
    }
    for (i = 0; i < sizeof(g_negs) / sizeof(g_negs[0]); ++i) {
        if (strcmp(g_negs[i].module, module) == 0) {
            if (n < (size_t)QA_OPTICS_NEG_COUNT) {
                filtered[n] = g_negs[i];
            }
            ++n;
        }
    }
    if (count != NULL) {
        *count = n;
    }
    return filtered;
}

static int fail(char *err, size_t err_size, const char *msg)
{
    if (err != NULL && err_size > 0u) {
        (void)snprintf(err, err_size, "%s", msg);
    }
    return -1;
}

int qa_optics_expected_validate(char *err, size_t err_size)
{
    size_t case_count = 0;
    size_t i, j;
    const qa_optics_case_expect *cases = qa_optics_cases(&case_count);
    int improved = 0, cost = 0, nochange = 0, worse = 0;
    size_t total_negs = 0;

    if (qa_optics_module_count() != 5u) {
        return fail(err, err_size, "optics module count must be 5");
    }
    if (case_count != 16u) {
        return fail(err, err_size, "frozen optics case table must contain 16 cases");
    }
    for (i = 0; i < qa_optics_module_count(); ++i) {
        const char *module = qa_optics_module_name(i);
        size_t roi_count = 0, metric_count = 0, neg_count = 0;
        const qa_optics_roi_expect *rois = qa_optics_module_rois(module, &roi_count);
        const qa_optics_metric_expect *metrics = qa_optics_module_metrics(module, &metric_count);
        const qa_optics_neg_expect *negs = qa_optics_negs(module, &neg_count);
        if (strcmp(module, "lsc") == 0) {
            if (roi_count != 5u) return fail(err, err_size, "lsc must have 5 primary ROIs");
        } else if (roi_count != 2u) {
            return fail(err, err_size, "module must have primary + guard ROI expectation");
        }
        if (rois == NULL || metrics == NULL || negs == NULL) {
            return fail(err, err_size, "module missing expected tables");
        }
        if (strcmp(module, "obc") == 0 && metric_count != 7u) return fail(err, err_size, "obc metric count != 7");
        if (strcmp(module, "lsc") == 0 && metric_count != 7u) return fail(err, err_size, "lsc metric count != 7");
        if (strcmp(module, "crosstalk") == 0 && metric_count != 8u)
            return fail(err, err_size, "crosstalk metric count != 8");
        if ((strcmp(module, "false_color") == 0 || strcmp(module, "pfc") == 0) && metric_count != 9u)
            return fail(err, err_size, "false_color/pfc metric count != 9");
        for (j = 0; j < roi_count; ++j) {
            if (rois[j].name == NULL || rois[j].name[0] == '\0' || rois[j].width == 0u || rois[j].height == 0u ||
                (rois[j].x % 2u) != 0u || (rois[j].y % 2u) != 0u || (rois[j].width % 2u) != 0u ||
                (rois[j].height % 2u) != 0u) {
                return fail(err, err_size, "ROI expectation invalid/not even aligned");
            }
        }
        for (j = 0; j < metric_count; ++j) {
            if (metrics[j].id == NULL || metrics[j].id[0] == '\0' || metrics[j].role == NULL ||
                metrics[j].direction == NULL || metrics[j].unit == NULL) {
                return fail(err, err_size, "metric metadata expectation empty");
            }
        }
        if (neg_count == 0u) {
            return fail(err, err_size, "module has no negative expectations");
        }
        total_negs += neg_count;
        {
            const qa_optics_case_expect *pos = qa_optics_find_case_for_module(module, "improved");
            const qa_optics_case_expect *side = qa_optics_find_case_for_module(module, "side_effect");
            const qa_optics_case_expect *noch = qa_optics_find_case_for_module(module, "nochange");
            if (pos == NULL || side == NULL || noch == NULL) {
                return fail(err, err_size, "module missing one of the three frozen cases");
            }
            if (strcmp(pos->expected_verdict, "improved") != 0 || strcmp(pos->expected_side_effect, "clean") != 0 ||
                strcmp(pos->expected_verdict_reason, "target_improved") != 0) {
                return fail(err, err_size, "positive expectation mismatch");
            }
            if (strcmp(side->expected_verdict, "improved_with_cost") != 0 ||
                strcmp(side->expected_side_effect, "cost") != 0 ||
                strcmp(side->expected_verdict_reason, "target_improved_with_side_effect_cost") != 0) {
                return fail(err, err_size, "side_effect expectation mismatch");
            }
            if (strcmp(noch->expected_verdict, "no_significant_change") != 0 ||
                strcmp(noch->expected_side_effect, "clean") != 0 ||
                strcmp(noch->expected_verdict_reason, "target_no_significant_change") != 0) {
                return fail(err, err_size, "nochange expectation mismatch");
            }
            ++improved;
            ++cost;
            ++nochange;
            if (strcmp(module, "obc") == 0) {
                const qa_optics_case_expect *crushed = qa_optics_find_case_for_module(module, "crushed");
                if (crushed == NULL || strcmp(crushed->case_id, "synthetic_obc_crushed") != 0 ||
                    strcmp(crushed->expected_verdict, "worse") != 0 ||
                    strcmp(crushed->expected_side_effect, "cost") != 0 ||
                    strcmp(crushed->expected_verdict_reason, "target_outcome_worse") != 0) {
                    return fail(err, err_size, "obc crushed expectation invalid");
                }
                ++worse;
            }
        }
    }
    if (improved != 5 || cost != 5 || nochange != 5 || worse != 1) {
        return fail(err, err_size, "case behavior distribution must be 5/5/5 + 1 crushed worse");
    }
    if (total_negs != 29u) {
        return fail(err, err_size, "negative inventory must contain 29 runs (4x6 + lsc 5)");
    }
    for (i = 0; i < case_count; ++i) {
        if (qa_optics_module_index(cases[i].module) < 0 || cases[i].case_id == NULL ||
            cases[i].expected_verdict == NULL) {
            return fail(err, err_size, "case table row invalid");
        }
    }
    return 0;
}
