#include "qa_render_expected.h"

#include <stdio.h>
#include <string.h>

static const qr_module_expect g_modules[QR_MODULE_COUNT] = {
    {"color_to_gray", "color_bars", "gray_steps", {ISP_EVAL_REF_FULL_COLOR}, 1, 0, 0},
    {"hsv", "color_chart", "neutral_guard", {ISP_EVAL_REF_COLOR_CHART}, 1, 0, 1},
    {"saturation", "color_patches", "neutral_guard", {ISP_EVAL_REF_COLOR_CHART}, 1, 0, 1},
    {"contrast_brightness", "tone_steps", "detail_guard", {ISP_EVAL_REF_FULL_COLOR}, 1, 0, 0},
    {"gamma", "gray_ramp", "color_guard", {ISP_EVAL_REF_FULL_COLOR}, 1, 0, 0},
    {"adaptive_gamma", "scene_target", "flicker_guard", {ISP_EVAL_REF_DARK, ISP_EVAL_REF_BRIGHT}, 2, 1, 0},
    {"color_transform", "color_bars", "range_guard", {ISP_EVAL_REF_FULL_COLOR}, 1, 0, 0},
    {"dehaze", "haze_region", "detail_guard", {ISP_EVAL_REF_FULL_COLOR}, 1, 0, 0},
    {"temperature_compensation", "scene_target", "color_guard", {ISP_EVAL_REF_FULL_COLOR}, 1, 1, 0},
};

static const qr_case_expect g_cases[QR_CASE_COUNT] = {
    {"color_to_gray", "synthetic_color_to_gray", QR_BEHAVIOR_IMPROVED, "improved", "improved", "clean",
     "target_improved"},
    {"color_to_gray", "synthetic_color_to_gray_sidefx", QR_BEHAVIOR_SIDE_EFFECT, "side_effect",
     "improved_with_cost", "cost", "target_improved_with_side_effect_cost"},
    {"color_to_gray", "synthetic_color_to_gray_nochange", QR_BEHAVIOR_NOCHANGE, "nochange",
     "no_significant_change", "clean", "target_no_significant_change"},

    {"hsv", "synthetic_hsv", QR_BEHAVIOR_IMPROVED, "improved", "improved", "clean", "target_improved"},
    {"hsv", "synthetic_hsv_sidefx", QR_BEHAVIOR_SIDE_EFFECT, "side_effect", "improved_with_cost", "cost",
     "target_improved_with_side_effect_cost"},
    {"hsv", "synthetic_hsv_nochange", QR_BEHAVIOR_NOCHANGE, "nochange", "no_significant_change", "clean",
     "target_no_significant_change"},

    {"saturation", "synthetic_saturation", QR_BEHAVIOR_IMPROVED, "improved", "improved", "clean",
     "target_improved"},
    {"saturation", "synthetic_saturation_sidefx", QR_BEHAVIOR_SIDE_EFFECT, "side_effect", "improved_with_cost",
     "cost", "target_improved_with_side_effect_cost"},
    {"saturation", "synthetic_saturation_nochange", QR_BEHAVIOR_NOCHANGE, "nochange",
     "no_significant_change", "clean", "target_no_significant_change"},

    {"contrast_brightness", "synthetic_contrast_brightness", QR_BEHAVIOR_IMPROVED, "improved", "improved",
     "clean", "target_improved"},
    {"contrast_brightness", "synthetic_contrast_brightness_sidefx", QR_BEHAVIOR_SIDE_EFFECT, "side_effect",
     "improved_with_cost", "cost", "target_improved_with_side_effect_cost"},
    {"contrast_brightness", "synthetic_contrast_brightness_nochange", QR_BEHAVIOR_NOCHANGE, "nochange",
     "no_significant_change", "clean", "target_no_significant_change"},

    {"gamma", "synthetic_gamma", QR_BEHAVIOR_IMPROVED, "improved", "improved", "clean", "target_improved"},
    {"gamma", "synthetic_gamma_sidefx", QR_BEHAVIOR_SIDE_EFFECT, "side_effect", "improved_with_cost", "cost",
     "target_improved_with_side_effect_cost"},
    {"gamma", "synthetic_gamma_nochange", QR_BEHAVIOR_NOCHANGE, "nochange", "no_significant_change", "clean",
     "target_no_significant_change"},

    {"adaptive_gamma", "synthetic_adaptive_gamma", QR_BEHAVIOR_IMPROVED, "improved", "improved", "clean",
     "target_improved"},
    {"adaptive_gamma", "synthetic_adaptive_gamma_sidefx", QR_BEHAVIOR_SIDE_EFFECT, "side_effect",
     "improved_with_cost", "cost", "target_improved_with_side_effect_cost"},
    {"adaptive_gamma", "synthetic_adaptive_gamma_nochange", QR_BEHAVIOR_NOCHANGE, "nochange",
     "no_significant_change", "clean", "target_no_significant_change"},

    {"color_transform", "synthetic_color_transform", QR_BEHAVIOR_IMPROVED, "improved", "improved", "clean",
     "target_improved"},
    {"color_transform", "synthetic_color_transform_sidefx", QR_BEHAVIOR_SIDE_EFFECT, "side_effect",
     "improved_with_cost", "cost", "target_improved_with_side_effect_cost"},
    {"color_transform", "synthetic_color_transform_nochange", QR_BEHAVIOR_NOCHANGE, "nochange",
     "no_significant_change", "clean", "target_no_significant_change"},

    {"dehaze", "synthetic_dehaze", QR_BEHAVIOR_IMPROVED, "improved", "improved", "clean", "target_improved"},
    {"dehaze", "synthetic_dehaze_sidefx", QR_BEHAVIOR_SIDE_EFFECT, "side_effect", "improved_with_cost", "cost",
     "target_improved_with_side_effect_cost"},
    {"dehaze", "synthetic_dehaze_nochange", QR_BEHAVIOR_NOCHANGE, "nochange", "no_significant_change",
     "clean", "target_no_significant_change"},

    {"temperature_compensation", "synthetic_temperature_compensation", QR_BEHAVIOR_IMPROVED, "improved",
     "improved", "clean", "target_improved"},
    {"temperature_compensation", "synthetic_temperature_compensation_sidefx", QR_BEHAVIOR_SIDE_EFFECT,
     "side_effect", "improved_with_cost", "cost", "target_improved_with_side_effect_cost"},
    {"temperature_compensation", "synthetic_temperature_compensation_nochange", QR_BEHAVIOR_NOCHANGE,
     "nochange", "no_significant_change", "clean", "target_no_significant_change"},
};

static void set_str(char *dst, size_t cap, const char *src)
{
    if (cap == 0u) {
        return;
    }
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    (void)snprintf(dst, cap, "%s", src);
}

static void build_reason_required(char *dst, size_t cap, const char *prefix, const char *ref_token)
{
    if (cap == 0u) {
        return;
    }
    if (ref_token != NULL && ref_token[0] != '\0') {
        (void)snprintf(dst, cap, "%s%s", prefix, ref_token);
    } else {
        (void)snprintf(dst, cap, "%s", prefix);
    }
}

static const char *ref_kind_name(isp_eval_ref_kind kind)
{
    const char *name = isp_eval_ref_kind_name(kind);
    return name != NULL ? name : "unknown";
}

static void add_neg(qr_neg_expect *slot, const char *module, qr_neg_action action, const char *kind_name,
                    int ref_index, int expected_exit, int require_no_report, int expect_unverified,
                    int expect_unmeasured, const char *reason_required, const char *reason_any, int strict_crops,
                    int allow_crop_error)
{
    memset(slot, 0, sizeof(*slot));
    slot->module = module;
    slot->action = action;
    set_str(slot->kind_name, sizeof(slot->kind_name), kind_name);
    slot->ref_index = ref_index;
    slot->expected_exit = expected_exit;
    slot->require_no_report = require_no_report;
    slot->expect_unverified = expect_unverified;
    slot->expect_unmeasured = expect_unmeasured;
    set_str(slot->reason_required, sizeof(slot->reason_required), reason_required);
    set_str(slot->reason_any, sizeof(slot->reason_any), reason_any);
    slot->strict_crops = strict_crops;
    slot->allow_crop_error = allow_crop_error;
}

static size_t fill_module_negs(const qr_module_expect *mod, qr_neg_expect *out, size_t cap)
{
    size_t n = 0;
    int i;
#define QR_ADD(action_, name_, ridx_, exit_, norep_, unver_, unmeas_, req_, any_, strict_, allow_)             \
    do {                                                                                                      \
        if (n < cap) {                                                                                        \
            add_neg(&out[n], mod->module, (action_), (name_), (ridx_), (exit_), (norep_), (unver_),           \
                    (unmeas_), (req_), (any_), (strict_), (allow_));                                          \
            ++n;                                                                                              \
        }                                                                                                     \
    } while (0)

    for (i = 0; i < mod->ref_count; ++i) {
        char name[64];
        char req[96];
        const char *kind = ref_kind_name(mod->refs[i]);
        (void)snprintf(name, sizeof(name), "missing_ref_%s", kind);
        build_reason_required(req, sizeof(req), "missing_reference:", kind);
        QR_ADD(QR_NEG_MISSING_REF, name, i, 0, 0, 1, -1, req, "", 1, 0);
    }
    if (mod->color_chart) {
        /* color_chart reference pixel dimensions are independent of arm ROI
         * dimensions by contract (grid-index comparison); the contract
         * dimension/grid guard for this family is a non-empty chart grid. */
        QR_ADD(QR_NEG_GRID_DIMENSION_MISMATCH, "grid_dimension_mismatch_color_chart", -1, 0, 0, 1, 1,
               "invalid_chart_grid", "", 1, 0);
    } else {
        for (i = 0; i < mod->ref_count; ++i) {
            char name[64];
            const char *kind = ref_kind_name(mod->refs[i]);
            (void)snprintf(name, sizeof(name), "ref_size_mismatch_%s", kind);
            QR_ADD(QR_NEG_REF_SIZE_MISMATCH, name, i, 0, 0, 1, -1, "reference",
                   "size|dimension|mismatch|width|height|shape|geometry", 1, 0);
        }
    }
    QR_ADD(QR_NEG_SWITCH_UNCONFIRMED, "switch_unconfirmed", -1, 0, 0, 1, 1, "switch_not_confirmed", "", 1, 0);
    QR_ADD(QR_NEG_MISSING_GUARD, "missing_guard", -1, 0, 0, 1, 1, "",
           "side_effect_not_measured|missing_roi|guard|missing_guard", 1, 0);
    QR_ADD(QR_NEG_WRONG_FRAME, "wrong_frame_out_of_range", -1, 0, 0, 1, 1, "sequence_out_of_range", "", 0, 1);
    QR_ADD(QR_NEG_TRUNCATED_MEDIA, "truncated_media", -1, 3, 1, 0, -1, "", "", 0, 0);
    for (i = 0; i < mod->ref_count; ++i) {
        char name[64];
        const char *kind = ref_kind_name(mod->refs[i]);
        (void)snprintf(name, sizeof(name), "truncated_ref_%s", kind);
        QR_ADD(QR_NEG_TRUNCATED_REF, name, i, 3, 1, 0, -1, "", "", 0, 0);
    }
    QR_ADD(QR_NEG_INVALID_REF, "invalid_ref", 0, 0, 0, 1, -1, "invalid_reference", "", 1, 0);
    QR_ADD(QR_NEG_DEGENERATE_REF, "degenerate_ref", 0, 0, 0, 1, -1, "",
           "degenerate|constant|uniform|flat|invalid_reference|not_distinct|distinguishable|non_varying|"
           "zero_variance",
           1, 0);
    if (mod->ref_count >= 2) {
        QR_ADD(QR_NEG_REFS_IDENTICAL, "refs_identical", 0, 0, 0, 1, -1, "",
               "distinguish|identical|dark|bright|reference", 1, 0);
    }
    QR_ADD(QR_NEG_REF_EQUALS_INPUT, "ref_equals_input", 0, 0, 0, 1, -1, "",
           "reference|input|identical|triggered|target|degenerate|invalid", 1, 0);
#undef QR_ADD
    return n;
}

const qr_module_expect *qr_modules(size_t *count)
{
    if (count != NULL) {
        *count = (size_t)QR_MODULE_COUNT;
    }
    return g_modules;
}

const qr_module_expect *qr_find_module(const char *module)
{
    size_t i;
    if (module == NULL) {
        return NULL;
    }
    for (i = 0; i < (size_t)QR_MODULE_COUNT; ++i) {
        if (strcmp(g_modules[i].module, module) == 0) {
            return &g_modules[i];
        }
    }
    return NULL;
}

const qr_case_expect *qr_cases(size_t *count)
{
    if (count != NULL) {
        *count = (size_t)QR_CASE_COUNT;
    }
    return g_cases;
}

const qr_case_expect *qr_find_case(const char *case_id)
{
    size_t i;
    if (case_id == NULL) {
        return NULL;
    }
    for (i = 0; i < (size_t)QR_CASE_COUNT; ++i) {
        if (strcmp(g_cases[i].case_id, case_id) == 0) {
            return &g_cases[i];
        }
    }
    return NULL;
}

const qr_case_expect *qr_case_for_module_behavior(const char *module, qr_behavior behavior)
{
    size_t i;
    if (module == NULL) {
        return NULL;
    }
    for (i = 0; i < (size_t)QR_CASE_COUNT; ++i) {
        if (strcmp(g_cases[i].module, module) == 0 && g_cases[i].behavior == behavior) {
            return &g_cases[i];
        }
    }
    return NULL;
}

const qr_neg_expect *qr_negs_for_module(const char *module, size_t *count)
{
    static qr_neg_expect filtered[QR_MAX_MODULE_NEGS];
    const qr_module_expect *mod;
    size_t n = 0;
    if (count != NULL) {
        *count = 0;
    }
    mod = qr_find_module(module);
    if (mod == NULL) {
        return NULL;
    }
    memset(filtered, 0, sizeof(filtered));
    n = fill_module_negs(mod, filtered, (size_t)QR_MAX_MODULE_NEGS);
    if (count != NULL) {
        *count = n;
    }
    return filtered;
}

const char *qr_behavior_name(qr_behavior behavior)
{
    switch (behavior) {
    case QR_BEHAVIOR_IMPROVED:
        return "improved";
    case QR_BEHAVIOR_SIDE_EFFECT:
        return "side_effect";
    case QR_BEHAVIOR_NOCHANGE:
        return "nochange";
    default:
        return "unknown";
    }
}

static int fail(char *err, size_t err_size, const char *msg)
{
    if (err != NULL && err_size > 0u) {
        (void)snprintf(err, err_size, "%s", msg);
    }
    return -1;
}

int qr_expected_validate(char *err, size_t err_size)
{
    size_t i, j;
    int dist[3] = {0, 0, 0};
    if (QR_MODULE_COUNT != 9 || QR_CASE_COUNT != 27) {
        return fail(err, err_size, "frozen counts must be 9 modules / 27 cases");
    }
    if (qr_modules(NULL) != g_modules || qr_cases(NULL) != g_cases) {
        return fail(err, err_size, "frozen table accessor mismatch");
    }
    for (i = 0; i < (size_t)QR_MODULE_COUNT; ++i) {
        const qr_module_expect *mod = &g_modules[i];
        size_t neg_count = 0;
        const qr_neg_expect *negs;
        int seen_missing_ref = 0, seen_size = 0, seen_grid = 0, seen_switch = 0, seen_guard = 0,
            seen_frame = 0, seen_trunc_media = 0;
        if (mod->module == NULL || mod->module[0] == '\0' || mod->primary_roi == NULL ||
            mod->primary_roi[0] == '\0' || mod->guard_roi == NULL || mod->guard_roi[0] == '\0') {
            return fail(err, err_size, "module expectation has empty token/ROI");
        }
        if (mod->ref_count < 1 || mod->ref_count > QR_MAX_MODULE_REFS) {
            return fail(err, err_size, "module ref count out of range");
        }
        {
            isp_eval_module m = ISP_EVAL_MODULE_UNKNOWN;
            if (!isp_eval_module_from_name(mod->module, &m) || m == ISP_EVAL_MODULE_UNKNOWN) {
                return fail(err, err_size, "module token not in public enum");
            }
        }
        for (j = 0; j < (size_t)mod->ref_count; ++j) {
            if (mod->refs[j] == ISP_EVAL_REF_COLOR_CHART && !mod->color_chart) {
                return fail(err, err_size, "color_chart ref must set color_chart flag");
            }
            if (mod->color_chart && mod->refs[j] != ISP_EVAL_REF_COLOR_CHART) {
                return fail(err, err_size, "chart module must use color_chart ref");
            }
        }
        if (mod->temporal && strcmp(mod->module, "adaptive_gamma") != 0 &&
            strcmp(mod->module, "temperature_compensation") != 0) {
            return fail(err, err_size, "temporal flag only for adaptive_gamma/temperature_compensation");
        }
        if ((strcmp(mod->module, "adaptive_gamma") == 0 || strcmp(mod->module, "temperature_compensation") == 0) &&
            !mod->temporal) {
            return fail(err, err_size, "temporal module missing temporal flag");
        }
        if (strcmp(mod->module, "adaptive_gamma") == 0 &&
            (mod->ref_count != 2 || mod->refs[0] != ISP_EVAL_REF_DARK || mod->refs[1] != ISP_EVAL_REF_BRIGHT)) {
            return fail(err, err_size, "adaptive_gamma must require ref.dark + ref.bright");
        }
        if (strcmp(mod->module, "temperature_compensation") == 0 &&
            (mod->ref_count != 1 || mod->refs[0] != ISP_EVAL_REF_FULL_COLOR)) {
            return fail(err, err_size, "temperature_compensation must require ref.full_color");
        }
        negs = qr_negs_for_module(mod->module, &neg_count);
        if (negs == NULL || neg_count == 0u || neg_count > (size_t)QR_MAX_MODULE_NEGS) {
            return fail(err, err_size, "negative inventory missing/overflow");
        }
        for (j = 0; j < neg_count; ++j) {
            const qr_neg_expect *ng = &negs[j];
            if (strcmp(ng->module, mod->module) != 0 || ng->kind_name[0] == '\0') {
                return fail(err, err_size, "negative row module/name invalid");
            }
            if (ng->action == QR_NEG_MISSING_REF) {
                ++seen_missing_ref;
                if (ng->ref_index < 0 || ng->ref_index >= mod->ref_count) {
                    return fail(err, err_size, "missing ref negative has bad ref_index");
                }
                {
                    char expected_req[96];
                    build_reason_required(expected_req, sizeof(expected_req), "missing_reference:",
                                          ref_kind_name(mod->refs[ng->ref_index]));
                    if (strcmp(ng->reason_required, expected_req) != 0) {
                        return fail(err, err_size, "missing ref negative reason token mismatch");
                    }
                }
            } else if (ng->action == QR_NEG_REF_SIZE_MISMATCH) {
                ++seen_size;
            } else if (ng->action == QR_NEG_GRID_DIMENSION_MISMATCH) {
                ++seen_grid;
            } else if (ng->action == QR_NEG_SWITCH_UNCONFIRMED) {
                ++seen_switch;
            } else if (ng->action == QR_NEG_MISSING_GUARD) {
                ++seen_guard;
            } else if (ng->action == QR_NEG_WRONG_FRAME) {
                ++seen_frame;
            } else if (ng->action == QR_NEG_TRUNCATED_MEDIA) {
                ++seen_trunc_media;
            }
            if (ng->expected_exit != 0 && ng->expected_exit != 3) {
                return fail(err, err_size, "negative expected exit must be 0 or 3");
            }
            if (ng->require_no_report && ng->strict_crops) {
                return fail(err, err_size, "no-report negative cannot require crops");
            }
            if (ng->expect_unmeasured != -1 && ng->expect_unmeasured != 0 && ng->expect_unmeasured != 1) {
                return fail(err, err_size, "expect_unmeasured must be -1/0/1");
            }
        }
        if (seen_missing_ref != mod->ref_count) {
            return fail(err, err_size, "every required ref needs a missing_reference negative");
        }
        if ((mod->color_chart ? (seen_grid < 1) : (seen_size < 1)) || seen_switch != 1 || seen_guard != 1 ||
            seen_frame != 1 || seen_trunc_media != 1) {
            return fail(err, err_size, "required negative kind missing for module");
        }
    }
    for (i = 0; i < (size_t)QR_CASE_COUNT; ++i) {
        const qr_case_expect *c = &g_cases[i];
        const qr_module_expect *mod = qr_find_module(c->module);
        char expect_id[128];
        if (mod == NULL) {
            return fail(err, err_size, "case references unknown module");
        }
        if (c->behavior < QR_BEHAVIOR_IMPROVED || c->behavior > QR_BEHAVIOR_NOCHANGE) {
            return fail(err, err_size, "case behavior enum invalid");
        }
        if (c->behavior == QR_BEHAVIOR_IMPROVED) {
            (void)snprintf(expect_id, sizeof(expect_id), "synthetic_%s", c->module);
        } else if (c->behavior == QR_BEHAVIOR_SIDE_EFFECT) {
            (void)snprintf(expect_id, sizeof(expect_id), "synthetic_%s_sidefx", c->module);
        } else {
            (void)snprintf(expect_id, sizeof(expect_id), "synthetic_%s_nochange", c->module);
        }
        if (strcmp(c->case_id, expect_id) != 0 || strcmp(c->behavior_id, qr_behavior_name(c->behavior)) != 0) {
            return fail(err, err_size, "case id/behavior id does not match frozen naming");
        }
        if (c->behavior == QR_BEHAVIOR_IMPROVED) {
            if (strcmp(c->expected_verdict, "improved") != 0 ||
                strcmp(c->expected_side_effect, "clean") != 0 ||
                strcmp(c->expected_verdict_reason, "target_improved") != 0) {
                return fail(err, err_size, "improved expectation mismatch");
            }
        } else if (c->behavior == QR_BEHAVIOR_SIDE_EFFECT) {
            if (strcmp(c->expected_verdict, "improved_with_cost") != 0 ||
                strcmp(c->expected_side_effect, "cost") != 0 ||
                strcmp(c->expected_verdict_reason, "target_improved_with_side_effect_cost") != 0) {
                return fail(err, err_size, "side_effect expectation mismatch");
            }
        } else {
            if (strcmp(c->expected_verdict, "no_significant_change") != 0 ||
                strcmp(c->expected_side_effect, "clean") != 0 ||
                strcmp(c->expected_verdict_reason, "target_no_significant_change") != 0) {
                return fail(err, err_size, "nochange expectation mismatch");
            }
        }
        ++dist[(int)c->behavior];
        for (j = 0; j < (size_t)QR_CASE_COUNT; ++j) {
            if (j != i && strcmp(g_cases[j].case_id, c->case_id) == 0) {
                return fail(err, err_size, "duplicate case_id in frozen table");
            }
        }
        (void)mod;
    }
    for (i = 0; i < (size_t)QR_MODULE_COUNT; ++i) {
        int hits[3] = {0, 0, 0};
        for (j = 0; j < (size_t)QR_CASE_COUNT; ++j) {
            if (strcmp(g_cases[j].module, g_modules[i].module) == 0) {
                ++hits[(int)g_cases[j].behavior];
            }
        }
        if (hits[0] != 1 || hits[1] != 1 || hits[2] != 1) {
            return fail(err, err_size, "module must have exactly one case per behavior");
        }
    }
    if (dist[0] != 9 || dist[1] != 9 || dist[2] != 9) {
        return fail(err, err_size, "case behavior distribution must be 9/9/9");
    }
    {
        size_t total_negs = 0;
        for (i = 0; i < (size_t)QR_MODULE_COUNT; ++i) {
            size_t nc = 0;
            (void)qr_negs_for_module(g_modules[i].module, &nc);
            total_negs += nc;
        }
        if (total_negs != 94u) {
            return fail(err, err_size, "negative inventory total must be 94 runs");
        }
    }
    return 0;
}
