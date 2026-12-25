#include "qa_chain.h"
#include "qa_e2e.h"
#include "qa_expected.h"
#include "qa_filechain.h"
#include "qa_util.h"

#include <stdio.h>
#include <string.h>

static void print_usage(void)
{
    (void)printf(
        "Usage: isp_eval_test_qa --mode <mode> [options]\n"
        "  --mode table\n"
        "  --mode file-interface --synth <exe> --work <dir>\n"
        "  --mode chain --module <3dnr|hdrwdr|alsc|ccm|demosaic> --synth <exe> --work <dir>\n"
        "  --mode generate --synth <exe> --work <dir>\n"
        "  --mode e2e-case --name <case> [--cli <exe> --samples <dir> --work <dir>]\n"
        "  --mode list-e2e\n");
}

static int run_table_mode(void)
{
    qa_ctx ctx;
    char err[256];
    const qa_case_expect *cases;
    size_t total = 0, i;
    size_t improved = 0, improved_cost = 0, worse = 0, nochange = 0;
    size_t unverified = 0;
    size_t e2e_count = 0, neg_count = 0, pos_count = 0, j;
    const qa_e2e_case *e2e;

    qa_ctx_init(&ctx, "expected_table");
    err[0] = '\0';
    if (qa_validate_expected_table(err, sizeof(err)) != 0) {
        QA_CHECK(&ctx, 0, "expected table invalid: %s", err);
    }
    cases = qa_cases(&total);
    for (i = 0; i < total; ++i) {
        const qa_case_expect *c = &cases[i];
        (void)printf("  case %-30s module=%-8s variant=%-26s verdict=%s\n", c->case_id, c->module_token,
                     c->variant_comment, c->expected_verdict);
        if (strcmp(c->expected_verdict, "improved") == 0) ++improved;
        else if (strcmp(c->expected_verdict, "improved_with_cost") == 0) ++improved_cost;
        else if (strcmp(c->expected_verdict, "worse") == 0) ++worse;
        else if (strcmp(c->expected_verdict, "no_significant_change") == 0) ++nochange;
        else if (strcmp(c->expected_verdict, "unverified") == 0) ++unverified;
    }
    QA_CHECK(&ctx, total == 19u, "expected 19 QA cases, got %lu", (unsigned long)total);
    QA_CHECK(&ctx, improved == 6u && improved_cost == 5u && worse == 1u && nochange == 6u && unverified == 1u,
             "verdict distribution improved=%lu improved_with_cost=%lu worse=%lu nochange=%lu unverified=%lu (expected 6/5/1/6/1)",
             (unsigned long)improved, (unsigned long)improved_cost, (unsigned long)worse,
             (unsigned long)nochange, (unsigned long)unverified);
    e2e = qa_e2e_cases(&e2e_count);
    for (j = 0; j < e2e_count; ++j) {
        QA_CHECK(&ctx, e2e[j].name != NULL && e2e[j].name[0] != '\0', "E2E test %lu has empty name",
                 (unsigned long)j);
        if (qa_e2e_is_negative(e2e[j].name)) {
            ++neg_count;
        } else {
            ++pos_count;
            QA_CHECK(&ctx, qa_find_case(e2e[j].name) != NULL, "normal E2E test '%s' not in case table",
                     e2e[j].name);
        }
        QA_CHECK(&ctx, qa_e2e_find(e2e[j].name) == &e2e[j], "E2E lookup failed for '%s'", e2e[j].name);
    }
    QA_CHECK(&ctx, e2e_count == 32u && pos_count == 19u && neg_count == 13u,
             "E2E inventory total=%lu normal=%lu negative=%lu (expected 32/19/13)", (unsigned long)e2e_count,
             (unsigned long)pos_count, (unsigned long)neg_count);
    (void)printf("qa expected_table: 19 frozen cases (6 improved, 5 improved_with_cost, 1 worse, 6 nochange, "
                 "1 unverified); "
                 "%lu E2E tests (%lu normal + %lu negative)\n",
                 (unsigned long)e2e_count, (unsigned long)pos_count, (unsigned long)neg_count);
    return qa_ctx_finish(&ctx);
}

static int run_list_e2e(void)
{
    size_t count = 0, i;
    const qa_e2e_case *cases = qa_e2e_cases(&count);
    for (i = 0; i < count; ++i) {
        (void)printf("qa.e2e.%s\n", cases[i].name);
    }
    return 0;
}

int main(int argc, char **argv)
{
    const char *mode = NULL;
    const char *synth = NULL;
    const char *work = NULL;
    const char *module = NULL;
    const char *name = NULL;
    const char *cli = NULL;
    const char *samples = NULL;
    int i;

    for (i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "--mode") == 0 && i + 1 < argc) {
            mode = argv[++i];
        } else if (strcmp(argv[i], "--synth") == 0 && i + 1 < argc) {
            synth = argv[++i];
        } else if (strcmp(argv[i], "--work") == 0 && i + 1 < argc) {
            work = argv[++i];
        } else if (strcmp(argv[i], "--module") == 0 && i + 1 < argc) {
            module = argv[++i];
        } else if (strcmp(argv[i], "--name") == 0 && i + 1 < argc) {
            name = argv[++i];
        } else if (strcmp(argv[i], "--cli") == 0 && i + 1 < argc) {
            cli = argv[++i];
        } else if (strcmp(argv[i], "--samples") == 0 && i + 1 < argc) {
            samples = argv[++i];
        } else {
            (void)fprintf(stderr, "isp_eval_test_qa: unknown or incomplete argument '%s'\n", argv[i]);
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
    if (strcmp(mode, "list-e2e") == 0) {
        return run_list_e2e();
    }
    if (strcmp(mode, "file-interface") == 0) {
        if (synth == NULL || work == NULL) {
            print_usage();
            return 2;
        }
        return qa_run_file_interface(synth, work);
    }
    if (strcmp(mode, "chain") == 0) {
        if (module == NULL || synth == NULL || work == NULL) {
            print_usage();
            return 2;
        }
        return qa_run_chain(module, synth, work);
    }
    if (strcmp(mode, "generate") == 0) {
        if (synth == NULL || work == NULL) {
            print_usage();
            return 2;
        }
        return qa_run_e2e_generate(synth, work);
    }
    if (strcmp(mode, "e2e-case") == 0) {
        if (name == NULL) {
            print_usage();
            return 2;
        }
        if (cli == NULL) {
            /* explicit UNRUN when the full CLI target is not present */
            if (qa_e2e_find(name) == NULL) {
                (void)printf("FAIL [%s]: unknown E2E test name\n", name);
                return 1;
            }
            (void)printf("UNRUN: qa.e2e.%s: isp_eval CLI target not present in this build (not executed, not "
                         "passed)\n",
                         name);
            return QA_SKIP_RETURN_CODE;
        }
        if (samples == NULL || work == NULL) {
            print_usage();
            return 2;
        }
        return qa_run_e2e_case(name, cli, samples, work);
    }
    (void)fprintf(stderr, "isp_eval_test_qa: unknown mode '%s'\n", mode);
    print_usage();
    return 2;
}
