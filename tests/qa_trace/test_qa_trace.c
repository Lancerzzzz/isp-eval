#include "qa_trace_expected.h"
#include "qa_trace_suite.h"
#include "qa_trace_util.h"
#include "qa_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void print_usage(void)
{
    (void)printf("Usage: isp_eval_test_qa_trace --mode <mode> [options]\n"
                 "  --mode table\n"
                 "  --mode module --module <trace token>\n"
                 "          --work <dir> --cli <exe> --synth-trace <exe>\n"
                 "          --module-present <0|1> --generator-present <0|1> --cli-present <0|1>\n"
                 "          --all-modules-present <0|1>\n");
}

static int run_table_mode(void)
{
    qa_ctx ctx;
    char err[256];
    size_t count = 0u;
    size_t i;
    size_t cases = 0u;
    size_t targets = 0u;
    size_t sidefx = 0u;
    size_t neg_total;

    qa_ctx_init(&ctx, "qa_trace.expected_table");
    err[0] = '\0';
    QA_CHECK(&ctx, qt_expected_validate(err, sizeof(err)) == 0, "frozen expected table invalid: %s", err);
    (void)qt_families(&count);
    QA_CHECK(&ctx, count == (size_t)QT_FAMILY_COUNT, "expected 15 families, got %lu", (unsigned long)count);
    for (i = 0u; i < count; ++i) {
        const qt_family_expect *f = &qt_families(NULL)[i];
        size_t t;
        (void)printf("family %-3s token=%-10s class=%-18s ref=%s targets=", f->family_id, f->token,
                     qt_family_class_name(f->family_class),
                     f->required_reference != NULL ? f->required_reference : "(none)");
        for (t = 0u; t < f->target_count; ++t) {
            (void)printf("%s%s[%s,%s]", t > 0u ? "," : "", f->targets[t].id, f->targets[t].unit,
                         qt_direction_name(f->targets[t].direction));
            ++targets;
        }
        if (f->has_side_effect_metric) {
            (void)printf(" sidefx=%s[%s,%s]", f->side_effect.id, f->side_effect.unit,
                         qt_direction_name(f->side_effect.direction));
            ++sidefx;
        } else {
            (void)printf(" sidefx=(none)");
        }
        (void)printf(" negatives=%lu\n", (unsigned long)qt_negative_count_for_family(f));
        (void)printf("  semantics normal=%s\n", f->normal_semantics);
        (void)printf("  semantics sidefx=%s\n", f->sidefx_semantics);
        (void)printf("  semantics nochange=%s\n", f->nochange_semantics);
        cases += (size_t)QT_BEHAVIOR_COUNT;
    }
    neg_total = qt_negative_total();
    QA_CHECK(&ctx, count == 15u, "expected 15 frozen families");
    QA_CHECK(&ctx, cases == 45u, "expected 45 synthetic cases (15 x 3), got %lu", (unsigned long)cases);
    QA_CHECK(&ctx, targets == 32u, "expected 32 required target metrics, got %lu", (unsigned long)targets);
    QA_CHECK(&ctx, sidefx == 14u, "expected 14 required side-effect metrics, got %lu", (unsigned long)sidefx);
    QA_CHECK(&ctx, neg_total == 340u, "expected 340 frozen negative runs, got %lu",
             (unsigned long)neg_total);
    (void)printf("qa trace expected_table: 15 families x 3 frozen cases (normal/sidefx/nochange) = 45 "
                 "positive CLI runs + %lu negative runs = %lu total; "
                 "log_format/controlled_ab/hardware_evidence derived independently from input facts; "
                 "DUMMY never improved; full build auto-enables 15 family CLI suites\n",
                 (unsigned long)neg_total, (unsigned long)(45u + neg_total));
    return qa_ctx_finish(&ctx);
}

static int run_module_mode(const char *module, const char *work, const char *cli, const char *synth,
                           int module_present, int generator_present, int cli_present,
                           int all_modules_present)
{
    const qt_family_expect *family = qt_find_family(module);
    char missing[512];
    char cli_abs[QT_PATH_MAX];
    char synth_abs[QT_PATH_MAX];
    char work_abs[QT_PATH_MAX];
    int first = 1;

    if (family == NULL) {
        (void)fprintf(stderr, "isp_eval_test_qa_trace: unknown module '%s'\n", module);
        return 2;
    }
    missing[0] = '\0';
    if (!generator_present) {
        (void)snprintf(missing + strlen(missing), sizeof(missing) - strlen(missing),
                       "%sisp_eval_synth_trace target not present", first ? "" : "; ");
        first = 0;
    }
    if (!cli_present) {
        (void)snprintf(missing + strlen(missing), sizeof(missing) - strlen(missing),
                       "%sisp_eval CLI or isp_eval_trace_io target not present", first ? "" : "; ");
        first = 0;
    }
    if (!module_present) {
        (void)snprintf(missing + strlen(missing), sizeof(missing) - strlen(missing),
                       "%sisp_eval_trace_%s target not present", first ? "" : "; ", family->token);
        first = 0;
    }
    if (!all_modules_present) {
        (void)snprintf(missing + strlen(missing), sizeof(missing) - strlen(missing),
                       "%sone or more of the 15 isp_eval_trace_<token> targets missing", first ? "" : "; ");
        first = 0;
    }
    if (!first) {
        (void)printf("UNRUN/SKIPPED: qa_trace.%s: %s; not executed, not passed "
                     "(3 positive cases + %lu negative runs planned)\n",
                     family->token, missing, (unsigned long)qt_negative_count_for_family(family));
        return QA_SKIP_RETURN_CODE;
    }
    if (qt_make_absolute(cli, cli_abs, sizeof(cli_abs)) != 0 || !qt_file_exists(cli_abs)) {
        (void)printf("FAIL [qa_trace.%s]: CLI executable missing despite target present: '%s'\n",
                     family->token, cli);
        return 1;
    }
    if (qt_make_absolute(synth, synth_abs, sizeof(synth_abs)) != 0 || !qt_file_exists(synth_abs)) {
        (void)printf("FAIL [qa_trace.%s]: isp_eval_synth_trace missing despite target present: '%s'\n",
                     family->token, synth);
        return 1;
    }
    if (qt_make_absolute(work, work_abs, sizeof(work_abs)) != 0) {
        (void)printf("FAIL [qa_trace.%s]: cannot resolve work dir\n", family->token);
        return 1;
    }
    return qt_run_module_suite(family, cli_abs, synth_abs, work_abs);
}

int main(int argc, char **argv)
{
    const char *mode = NULL;
    const char *module = NULL;
    const char *work = NULL;
    const char *cli = NULL;
    const char *synth = NULL;
    int module_present = 0;
    int generator_present = 0;
    int cli_present = 0;
    int all_modules_present = 0;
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
        } else if (strcmp(argv[i], "--synth-trace") == 0 && i + 1 < argc) {
            synth = argv[++i];
        } else if (strcmp(argv[i], "--module-present") == 0 && i + 1 < argc) {
            module_present = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--generator-present") == 0 && i + 1 < argc) {
            generator_present = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--cli-present") == 0 && i + 1 < argc) {
            cli_present = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--all-modules-present") == 0 && i + 1 < argc) {
            all_modules_present = atoi(argv[++i]);
        } else {
            (void)fprintf(stderr, "isp_eval_test_qa_trace: unknown or incomplete argument '%s'\n", argv[i]);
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
        if (module == NULL || qt_find_family(module) == NULL || work == NULL || cli == NULL || synth == NULL) {
            print_usage();
            return 2;
        }
        return run_module_mode(module, work, cli, synth, module_present, generator_present, cli_present,
                               all_modules_present);
    }
    (void)fprintf(stderr, "isp_eval_test_qa_trace: unknown mode '%s'\n", mode);
    print_usage();
    return 2;
}
