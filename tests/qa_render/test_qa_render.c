#include "qa_render_expected.h"
#include "qa_render_suite.h"
#include "qa_render_util.h"
#include "qa_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_usage(void)
{
    (void)printf("Usage: isp_eval_test_qa_render --mode <mode> [options]\n"
                 "  --mode table\n"
                 "  --mode module --module <v0.4 module token>\n"
                 "          --work <dir> --cli <exe> --synth-render <exe>\n"
                 "          --module-present <0|1> --generator-present <0|1> --cli-present <0|1>\n");
}

static const char *qr_ref_kind_token(isp_eval_ref_kind kind)
{
    const char *name = isp_eval_ref_kind_name(kind);
    return name != NULL ? name : "unknown";
}

static int run_table_mode(void)
{
    qa_ctx ctx;
    char err[256];
    size_t count = 0, i;
    const qr_case_expect *cases;
    size_t total_negs = 0;
    qa_ctx_init(&ctx, "qa_render.expected_table");
    err[0] = '\0';
    QA_CHECK(&ctx, qr_expected_validate(err, sizeof(err)) == 0, "frozen expected table invalid: %s", err);
    cases = qr_cases(&count);
    for (i = 0; i < count; ++i) {
        (void)printf("  case %-24s %-36s variant=%-11s verdict=%-22s side_effect=%-6s reason=%s\n",
                     cases[i].module, cases[i].case_id, cases[i].behavior_id, cases[i].expected_verdict,
                     cases[i].expected_side_effect, cases[i].expected_verdict_reason);
    }
    for (i = 0; i < (size_t)QR_MODULE_COUNT; ++i) {
        const qr_module_expect *m = &qr_modules(NULL)[i];
        size_t neg_count = 0;
        size_t r;
        (void)qr_negs_for_module(m->module, &neg_count);
        total_negs += neg_count;
        (void)printf("  module %-24s temporal=%d chart=%d primary=%s guard=%s refs=", m->module, m->temporal,
                     m->color_chart, m->primary_roi, m->guard_roi);
        for (r = 0; r < (size_t)m->ref_count; ++r) {
            (void)printf("%s%s", r > 0u ? "+" : "", qr_ref_kind_token(m->refs[r]));
        }
        (void)printf(" negatives=%lu\n", (unsigned long)neg_count);
    }
    QA_CHECK(&ctx, count == (size_t)QR_CASE_COUNT, "expected %d frozen cases, got %lu", QR_CASE_COUNT,
             (unsigned long)count);
    QA_CHECK(&ctx, qr_modules(NULL) != NULL && QR_MODULE_COUNT == 9, "expected 9 frozen modules");
    QA_CHECK(&ctx, total_negs == 94u, "expected 94 frozen negative runs, got %lu", (unsigned long)total_negs);
    (void)printf("qa render expected_table: 9 modules x 3 frozen behaviors = 27 cases "
                 "(improved / improved_with_cost / no_significant_change) + 94 negative runs; "
                 "full build auto-enables 9 module CLI suites\n");
    return qa_ctx_finish(&ctx);
}

static int run_module_mode(const char *module, const char *work, const char *cli, const char *synth,
                           int module_present, int generator_present, int cli_present)
{
    char missing[512];
    char cli_abs[QR_PATH_MAX], synth_abs[QR_PATH_MAX], work_abs[QR_PATH_MAX];
    int first = 1;
    size_t neg_count = 0;
    const qr_module_expect *mod = qr_find_module(module);
    if (mod == NULL) {
        (void)fprintf(stderr, "isp_eval_test_qa_render: unknown module '%s'\n", module);
        return 2;
    }
    (void)qr_negs_for_module(module, &neg_count);
    missing[0] = '\0';
    if (!generator_present) {
        (void)snprintf(missing + strlen(missing), sizeof(missing) - strlen(missing),
                       "%sisp_eval_synth_render target not present", first ? "" : "; ");
        first = 0;
    }
    if (!module_present) {
        (void)snprintf(missing + strlen(missing), sizeof(missing) - strlen(missing),
                       "%sisp_eval_%s module target not present", first ? "" : "; ", module);
        first = 0;
    }
    if (!cli_present) {
        (void)snprintf(missing + strlen(missing), sizeof(missing) - strlen(missing),
                       "%sisp_eval CLI/report/io target not present", first ? "" : "; ");
        first = 0;
    }
    if (!first) {
        (void)printf("UNRUN: qa_render.%s: %s; not executed, not passed "
                     "(3 normal cases + %lu negative runs planned)\n",
                     module, missing, (unsigned long)neg_count);
        return QA_SKIP_RETURN_CODE;
    }
    if (qa_make_absolute(cli, cli_abs, sizeof(cli_abs)) != 0 || !qa_file_exists(cli_abs)) {
        (void)printf("FAIL [qa_render.%s]: CLI executable missing despite target present: '%s'\n", module,
                     cli);
        return 1;
    }
    if (qa_make_absolute(synth, synth_abs, sizeof(synth_abs)) != 0 || !qa_file_exists(synth_abs)) {
        (void)printf("FAIL [qa_render.%s]: isp_eval_synth_render missing despite target present: '%s'\n",
                     module, synth);
        return 1;
    }
    if (qa_make_absolute(work, work_abs, sizeof(work_abs)) != 0) {
        (void)printf("FAIL [qa_render.%s]: cannot resolve work dir\n", module);
        return 1;
    }
    return qr_run_module_suite(module, cli_abs, synth_abs, work_abs);
}

int main(int argc, char **argv)
{
    const char *mode = NULL, *module = NULL, *work = NULL, *cli = NULL, *synth = NULL;
    int module_present = 0, generator_present = 0, cli_present = 0;
    int i;
    for (i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--mode") == 0 && i + 1 < argc) mode = argv[++i];
        else if (strcmp(argv[i], "--module") == 0 && i + 1 < argc) module = argv[++i];
        else if (strcmp(argv[i], "--work") == 0 && i + 1 < argc) work = argv[++i];
        else if (strcmp(argv[i], "--cli") == 0 && i + 1 < argc) cli = argv[++i];
        else if (strcmp(argv[i], "--synth-render") == 0 && i + 1 < argc) synth = argv[++i];
        else if (strcmp(argv[i], "--module-present") == 0 && i + 1 < argc) module_present = atoi(argv[++i]);
        else if (strcmp(argv[i], "--generator-present") == 0 && i + 1 < argc) generator_present = atoi(argv[++i]);
        else if (strcmp(argv[i], "--cli-present") == 0 && i + 1 < argc) cli_present = atoi(argv[++i]);
        else {
            (void)fprintf(stderr, "isp_eval_test_qa_render: unknown or incomplete argument '%s'\n", argv[i]);
            print_usage();
            return 2;
        }
    }
    if (mode == NULL) {
        print_usage();
        return 2;
    }
    if (strcmp(mode, "table") == 0) {
        return run_table_mode();
    }
    if (strcmp(mode, "module") == 0) {
        if (module == NULL || qr_find_module(module) == NULL || work == NULL || cli == NULL || synth == NULL) {
            print_usage();
            return 2;
        }
        return run_module_mode(module, work, cli, synth, module_present, generator_present, cli_present);
    }
    (void)fprintf(stderr, "isp_eval_test_qa_render: unknown mode '%s'\n", mode);
    print_usage();
    return 2;
}
