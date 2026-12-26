#include "qa_detail_expected.h"

#include <stdio.h>
#include <string.h>

static const char *const g_detail_modules[] = {
    "luma_nr",
    "chroma_nr",
    "sharpness",
    "dpc",
    "despike",
};

static const qd_case_expect g_cases[] = {
    {"luma_nr", QD_BEHAVIOR_IMPROVED, "target_improved", "improved", "clean", "target_improved", 1},
    {"luma_nr", QD_BEHAVIOR_NOCHANGE, "same_input_unchanged", "no_significant_change", "clean",
     "target_no_significant_change", 0},
    {"luma_nr", QD_BEHAVIOR_COST, "improved_with_cost", "improved_with_cost", "cost",
     "target_improved_with_side_effect_cost", 1},

    {"chroma_nr", QD_BEHAVIOR_IMPROVED, "target_improved", "improved", "clean", "target_improved", 1},
    {"chroma_nr", QD_BEHAVIOR_NOCHANGE, "same_input_unchanged", "no_significant_change", "clean",
     "target_no_significant_change", 0},
    {"chroma_nr", QD_BEHAVIOR_COST, "improved_with_cost", "improved_with_cost", "cost",
     "target_improved_with_side_effect_cost", 1},

    {"sharpness", QD_BEHAVIOR_IMPROVED, "target_improved", "improved", "clean", "target_improved", 1},
    {"sharpness", QD_BEHAVIOR_NOCHANGE, "same_input_unchanged", "no_significant_change", "clean",
     "target_no_significant_change", 0},
    {"sharpness", QD_BEHAVIOR_COST, "improved_with_cost", "improved_with_cost", "cost",
     "target_improved_with_side_effect_cost", 1},

    {"dpc", QD_BEHAVIOR_IMPROVED, "target_improved", "improved", "clean", "target_improved", 1},
    {"dpc", QD_BEHAVIOR_NOCHANGE, "same_input_unchanged", "no_significant_change", "clean",
     "target_no_significant_change", 0},
    {"dpc", QD_BEHAVIOR_COST, "improved_with_cost", "improved_with_cost", "cost",
     "target_improved_with_side_effect_cost", 1},

    {"despike", QD_BEHAVIOR_IMPROVED, "target_improved", "improved", "clean", "target_improved", 1},
    {"despike", QD_BEHAVIOR_NOCHANGE, "same_input_unchanged", "no_significant_change", "clean",
     "target_no_significant_change", 0},
    {"despike", QD_BEHAVIOR_COST, "improved_with_cost", "improved_with_cost", "cost",
     "target_improved_with_side_effect_cost", 1},
};

static const qd_neg_expect g_negs[] = {
    {QD_NEG_SWITCH, "switch_unconfirmed", "switch_not_confirmed", 0, 1, 0},
    {QD_NEG_MISSING_GUARD, "missing_guard", "side_effect_not_measured", 0, 1, 0},
    {QD_NEG_TRUNCATED, "truncated_media", NULL, 3, 0, 1},
    {QD_NEG_AB_MISMATCH, "ab_matrix_mismatch", "ab_mismatch", 0, 0, 0},
    {QD_NEG_GUARD_OOB, "guard_out_of_bounds", "invalid_roi", 0, 0, 0},
};

const qd_case_expect *qd_case_expects(size_t *count)
{
    if (count != NULL) {
        *count = sizeof(g_cases) / sizeof(g_cases[0]);
    }
    return g_cases;
}

size_t qd_detail_module_count(void)
{
    return sizeof(g_detail_modules) / sizeof(g_detail_modules[0]);
}

const char *qd_detail_module_name(size_t module_index)
{
    if (module_index >= qd_detail_module_count()) {
        return NULL;
    }
    return g_detail_modules[module_index];
}

int qd_module_is_detail(const char *module)
{
    size_t i;
    if (module == NULL) {
        return 0;
    }
    for (i = 0; i < qd_detail_module_count(); ++i) {
        if (strcmp(module, g_detail_modules[i]) == 0) {
            return 1;
        }
    }
    return 0;
}

const char *qd_behavior_id(qd_behavior behavior)
{
    switch (behavior) {
    case QD_BEHAVIOR_IMPROVED:
        return "target_improved";
    case QD_BEHAVIOR_NOCHANGE:
        return "same_input_unchanged";
    case QD_BEHAVIOR_COST:
        return "improved_with_cost";
    default:
        return "unknown";
    }
}

const qd_case_expect *qd_find_case_expect(const char *module, qd_behavior behavior)
{
    size_t i;
    const qd_case_expect *cases = qd_case_expects(NULL);
    size_t count = sizeof(g_cases) / sizeof(g_cases[0]);
    for (i = 0; i < count; ++i) {
        if (strcmp(cases[i].module, module) == 0 && cases[i].behavior == behavior) {
            return &cases[i];
        }
    }
    return NULL;
}

const qd_case_expect *qd_find_case_expect_by_module_index(size_t module_index, qd_behavior behavior)
{
    const char *module = qd_detail_module_name(module_index);
    if (module == NULL) {
        return NULL;
    }
    return qd_find_case_expect(module, behavior);
}

const qd_neg_expect *qd_neg_expects(size_t *count)
{
    if (count != NULL) {
        *count = sizeof(g_negs) / sizeof(g_negs[0]);
    }
    return g_negs;
}

static int fail(char *err, size_t err_size, const char *message)
{
    if (err != NULL && err_size > 0u) {
        (void)snprintf(err, err_size, "%s", message);
    }
    return -1;
}

int qd_expected_table_validate(char *err, size_t err_size)
{
    size_t case_count = 0;
    size_t modules = qd_detail_module_count();
    size_t i, j;
    const qd_case_expect *cases = qd_case_expects(&case_count);
    size_t neg_count = 0;
    const qd_neg_expect *negs = qd_neg_expects(&neg_count);
    int improved = 0, nochange = 0, cost = 0;

    if (modules != 5u) {
        return fail(err, err_size, "detail module count must be 5");
    }
    if (case_count != 15u) {
        return fail(err, err_size, "frozen case count must be 15 (5 modules x 3 behaviors)");
    }
    if (neg_count != (size_t)QD_NEG_COUNT || neg_count != 5u) {
        return fail(err, err_size, "negative inventory must contain 5 kinds");
    }
    for (i = 0; i < modules; ++i) {
        const char *name = g_detail_modules[i];
        int seen[QD_BEHAVIOR_COUNT] = {0, 0, 0};
        if (name == NULL || name[0] == '\0') {
            return fail(err, err_size, "empty module token in table");
        }
        for (j = 0; j < case_count; ++j) {
            const qd_case_expect *c = &cases[j];
            if (strcmp(c->module, name) != 0) {
                continue;
            }
            if ((int)c->behavior < 0 || c->behavior >= QD_BEHAVIOR_COUNT) {
                return fail(err, err_size, "case behavior out of range");
            }
            if (seen[c->behavior]) {
                return fail(err, err_size, "duplicate module/behavior row");
            }
            seen[c->behavior] = 1;
            if (c->behavior_id == NULL || c->behavior_id[0] == '\0' || c->expected_verdict == NULL ||
                c->expected_side_effect == NULL || c->expected_verdict_reason == NULL) {
                return fail(err, err_size, "case expectation has empty token");
            }
            if (c->behavior == QD_BEHAVIOR_IMPROVED) {
                if (strcmp(c->expected_verdict, "improved") != 0 || strcmp(c->expected_side_effect, "clean") != 0 ||
                    strcmp(c->expected_verdict_reason, "target_improved") != 0 || c->expect_target_improved != 1) {
                    return fail(err, err_size, "improved row does not match contract finalize table");
                }
                ++improved;
            } else if (c->behavior == QD_BEHAVIOR_NOCHANGE) {
                if (strcmp(c->expected_verdict, "no_significant_change") != 0 ||
                    strcmp(c->expected_side_effect, "clean") != 0 ||
                    strcmp(c->expected_verdict_reason, "target_no_significant_change") != 0 ||
                    c->expect_target_improved != 0) {
                    return fail(err, err_size, "nochange row does not match contract finalize table");
                }
                ++nochange;
            } else {
                if (strcmp(c->expected_verdict, "improved_with_cost") != 0 ||
                    strcmp(c->expected_side_effect, "cost") != 0 ||
                    strcmp(c->expected_verdict_reason, "target_improved_with_side_effect_cost") != 0 ||
                    c->expect_target_improved != 1) {
                    return fail(err, err_size, "cost row does not match contract finalize table");
                }
                ++cost;
            }
        }
        for (j = 0; j < (size_t)QD_BEHAVIOR_COUNT; ++j) {
            if (!seen[j]) {
                return fail(err, err_size, "module missing one of the three frozen behaviors");
            }
        }
    }
    for (j = 0; j < case_count; ++j) {
        if (!qd_module_is_detail(cases[j].module)) {
            return fail(err, err_size, "unknown module token in frozen cases");
        }
    }
    if (improved != 5 || nochange != 5 || cost != 5) {
        return fail(err, err_size, "frozen behavior distribution must be 5/5/5");
    }
    for (i = 0; i < neg_count; ++i) {
        if (negs[i].kind_name == NULL || negs[i].kind_name[0] == '\0') {
            return fail(err, err_size, "negative kind has empty name");
        }
        if (negs[i].kind == QD_NEG_TRUNCATED) {
            if (negs[i].expect_exit != 3 || negs[i].require_no_report != 1 || negs[i].reason_substring != NULL) {
                return fail(err, err_size, "truncated negative expectation invalid");
            }
        } else {
            if (negs[i].expect_exit != 0 || negs[i].reason_substring == NULL ||
                negs[i].reason_substring[0] == '\0') {
                return fail(err, err_size, "report negative expectation invalid");
            }
        }
    }
    return 0;
}
