#include "qa_detail_expected.h"
#include "qa_detail_suite.h"
#include "qa_detail_util.h"
#include "qa_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_usage(void)
{
    (void)printf("Usage: isp_eval_test_qa_detail --mode <mode> [options]\n"
                 "  --mode table\n"
                 "  --mode module --module <luma_nr|chroma_nr|sharpness|dpc|despike>\n"
                 "          --work <dir> --cli <exe> --synth-detail <exe>\n"
                 "          --module-present <0|1> --generator-present <0|1> --cli-present <0|1>\n");
}

static int run_table_mode(void)
{
    qa_ctx ctx;
    char err[256];
    size_t count = 0;
    size_t neg_count = 0;
    size_t i;
    const qd_case_expect *cases;
    const qd_neg_expect *negs;

    qa_ctx_init(&ctx, "qa_detail.expected_table");
    err[0] = '\0';
    QA_CHECK(&ctx, qd_expected_table_validate(err, sizeof(err)) == 0, "frozen expected table invalid: %s", err);
    cases = qd_case_expects(&count);
    negs = qd_neg_expects(&neg_count);
    for (i = 0; i < count; ++i) {
        (void)printf("  case %-10s %-20s verdict=%-22s side_effect=%-10s reason=%s\n", cases[i].module,
                     cases[i].behavior_id, cases[i].expected_verdict, cases[i].expected_side_effect,
                     cases[i].expected_verdict_reason);
    }
    for (i = 0; i < neg_count; ++i) {
        (void)printf("  negative %-20s exit=%d require_unmeasured=%d require_no_report=%d reason_substring=%s\n",
                     negs[i].kind_name, negs[i].expect_exit, negs[i].require_unmeasured, negs[i].require_no_report,
                     negs[i].reason_substring != NULL ? negs[i].reason_substring : "(no report expected)");
    }
    QA_CHECK(&ctx, count == 15u, "expected 15 frozen detail cases, got %lu", (unsigned long)count);
    QA_CHECK(&ctx, neg_count == 5u, "expected 5 negative kinds per module, got %lu", (unsigned long)neg_count);
    QA_CHECK(&ctx, qd_detail_module_count() == 5u, "expected 5 detail modules");
    (void)printf("qa detail expected_table: 5 modules x 3 frozen behaviors (15 cases) + 5 modules x 5 negative "
                 "runs (25 negatives); full build auto-enables 5 module CLI suites\n");
    return qa_ctx_finish(&ctx);
}

static int run_module_mode(const char *module, const char *work, const char *cli, const char *synth_detail,
                           int module_present, int generator_present, int cli_present)
{
    char missing[512];
    char cli_abs[QD_PATH_MAX];
    char synth_abs[QD_PATH_MAX];
    char work_abs[QD_PATH_MAX];
    int first = 1;

    missing[0] = '\0';
    if (!generator_present) {
        (void)snprintf(missing + strlen(missing), sizeof(missing) - strlen(missing),
                       "%sisp_eval_synth_detail target not present", first ? "" : "; ");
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
        (void)printf("UNRUN: qa_detail.%s: %s; not executed, not passed (3 cases + 5 negatives planned)\n", module,
                     missing);
        return QA_SKIP_RETURN_CODE;
    }
    if (qa_make_absolute(cli, cli_abs, sizeof(cli_abs)) != 0 || !qa_file_exists(cli_abs)) {
        (void)printf("FAIL [qa_detail.%s]: CLI executable missing despite target present: '%s'\n", module, cli);
        return 1;
    }
    if (qa_make_absolute(synth_detail, synth_abs, sizeof(synth_abs)) != 0 || !qa_file_exists(synth_abs)) {
        (void)printf("FAIL [qa_detail.%s]: isp_eval_synth_detail executable missing despite target present: '%s'\n",
                     module, synth_detail);
        return 1;
    }
    if (qa_make_absolute(work, work_abs, sizeof(work_abs)) != 0) {
        (void)printf("FAIL [qa_detail.%s]: cannot resolve work dir\n", module);
        return 1;
    }
    return qd_run_module_suite(module, cli_abs, synth_abs, work_abs);
}

int main(int argc, char **argv)
{
    const char *mode = NULL;
    const char *module = NULL;
    const char *work = NULL;
    const char *cli = NULL;
    const char *synth_detail = NULL;
    int module_present = 0;
    int generator_present = 0;
    int cli_present = 0;
    int i;

    for (i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--mode") == 0 && i + 1 < argc) {
            mode = argv[++i];
        } else if (strcmp(argv[i], "--module") == 0 && i + 1 < argc) {
            module = argv[++i];
        } else if (strcmp(argv[i], "--work") == 0 && i + 1 < argc) {
            work = argv[++i];
        } else if (strcmp(argv[i], "--cli") == 0 && i + 1 < argc) {
            cli = argv[++i];
        } else if (strcmp(argv[i], "--synth-detail") == 0 && i + 1 < argc) {
            synth_detail = argv[++i];
        } else if (strcmp(argv[i], "--module-present") == 0 && i + 1 < argc) {
            module_present = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--generator-present") == 0 && i + 1 < argc) {
            generator_present = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--cli-present") == 0 && i + 1 < argc) {
            cli_present = atoi(argv[++i]);
        } else {
            (void)fprintf(stderr, "isp_eval_test_qa_detail: unknown or incomplete argument '%s'\n", argv[i]);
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
        if (module == NULL || !qd_module_is_detail(module) || work == NULL || cli == NULL || synth_detail == NULL) {
            print_usage();
            return 2;
        }
        return run_module_mode(module, work, cli, synth_detail, module_present, generator_present, cli_present);
    }
    (void)fprintf(stderr, "isp_eval_test_qa_detail: unknown mode '%s'\n", mode);
    print_usage();
    return 2;
}
