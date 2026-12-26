#include "qa_optics_expected.h"
#include "qa_optics_suite.h"
#include "qa_optics_util.h"
#include "qa_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_usage(void)
{
    (void)printf("Usage: isp_eval_test_qa_optics --mode <mode> [options]\n"
                 "  --mode table\n"
                 "  --mode module --module <obc|lsc|crosstalk|false_color|pfc>\n"
                 "          --work <dir> --cli <exe> --synth-optics <exe>\n"
                 "          --module-present <0|1> --generator-present <0|1> --cli-present <0|1>\n");
}

static int run_table_mode(void)
{
    qa_ctx ctx;
    char err[256];
    size_t count = 0, i;
    const qa_optics_case_expect *cases;
    qa_ctx_init(&ctx, "qa_optics.expected_table");
    err[0] = '\0';
    QA_CHECK(&ctx, qa_optics_expected_validate(err, sizeof(err)) == 0, "frozen expected table invalid: %s", err);
    cases = qa_optics_cases(&count);
    for (i = 0; i < count; ++i) {
        (void)printf("  case %-12s %-32s variant=%-10s verdict=%-22s side_effect=%-6s reason=%s\n",
                     cases[i].module, cases[i].case_id, cases[i].behavior_id, cases[i].expected_verdict,
                     cases[i].expected_side_effect, cases[i].expected_verdict_reason);
    }
    for (i = 0; i < qa_optics_module_count(); ++i) {
        const char *m = qa_optics_module_name(i);
        size_t rc = 0, mc = 0, nc = 0;
        const qa_optics_roi_expect *r = qa_optics_module_rois(m, &rc);
        const qa_optics_metric_expect *me = qa_optics_module_metrics(m, &mc);
        const qa_optics_neg_expect *ng = qa_optics_negs(m, &nc);
        (void)printf("  module %-12s rois=%lu metrics=%lu negatives=%lu", m, (unsigned long)rc,
                     (unsigned long)mc, (unsigned long)nc);
        if (r != NULL && me != NULL && ng != NULL) (void)printf(" (table ok)\n");
        else (void)printf(" (table missing)\n");
    }
    QA_CHECK(&ctx, count == 16u, "expected 16 frozen optics cases, got %lu", (unsigned long)count);
    QA_CHECK(&ctx, qa_optics_module_count() == 5u, "expected 5 optics modules");
    (void)printf("qa optics expected_table: 5 modules x 3 frozen behaviors + obc crushed (16 cases) + 29 negative runs; "
                 "full build auto-enables 5 module CLI suites\n");
    return qa_ctx_finish(&ctx);
}

static int run_module_mode(const char *module, const char *work, const char *cli, const char *synth,
                           int module_present, int generator_present, int cli_present)
{
    char missing[512];
    char cli_abs[QO_PATH_MAX], synth_abs[QO_PATH_MAX], work_abs[QO_PATH_MAX];
    int first = 1;
    missing[0] = '\0';
    if (!generator_present) {
        (void)snprintf(missing + strlen(missing), sizeof(missing) - strlen(missing),
                       "%sisp_eval_synth_optics target not present", first ? "" : "; ");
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
        (void)printf("UNRUN: qa_optics.%s: %s; not executed, not passed (3 cases + negatives planned)\n", module,
                     missing);
        return QA_SKIP_RETURN_CODE;
    }
    if (qa_make_absolute(cli, cli_abs, sizeof(cli_abs)) != 0 || !qa_file_exists(cli_abs)) {
        (void)printf("FAIL [qa_optics.%s]: CLI executable missing despite target present: '%s'\n", module, cli);
        return 1;
    }
    if (qa_make_absolute(synth, synth_abs, sizeof(synth_abs)) != 0 || !qa_file_exists(synth_abs)) {
        (void)printf("FAIL [qa_optics.%s]: isp_eval_synth_optics missing despite target present: '%s'\n", module,
                     synth);
        return 1;
    }
    if (qa_make_absolute(work, work_abs, sizeof(work_abs)) != 0) {
        (void)printf("FAIL [qa_optics.%s]: cannot resolve work dir\n", module);
        return 1;
    }
    return qa_optics_run_module_suite(module, cli_abs, synth_abs, work_abs);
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
        else if (strcmp(argv[i], "--synth-optics") == 0 && i + 1 < argc) synth = argv[++i];
        else if (strcmp(argv[i], "--module-present") == 0 && i + 1 < argc) module_present = atoi(argv[++i]);
        else if (strcmp(argv[i], "--generator-present") == 0 && i + 1 < argc) generator_present = atoi(argv[++i]);
        else if (strcmp(argv[i], "--cli-present") == 0 && i + 1 < argc) cli_present = atoi(argv[++i]);
        else {
            (void)fprintf(stderr, "isp_eval_test_qa_optics: unknown or incomplete argument '%s'\n", argv[i]);
            print_usage();
            return 2;
        }
    }
    if (mode == NULL) {
        print_usage();
        return 2;
    }
    if (strcmp(mode, "table") == 0) return run_table_mode();
    if (strcmp(mode, "module") == 0) {
        if (module == NULL || qa_optics_module_index(module) < 0 || work == NULL || cli == NULL || synth == NULL) {
            print_usage();
            return 2;
        }
        return run_module_mode(module, work, cli, synth, module_present, generator_present, cli_present);
    }
    (void)fprintf(stderr, "isp_eval_test_qa_optics: unknown mode '%s'\n", mode);
    print_usage();
    return 2;
}
