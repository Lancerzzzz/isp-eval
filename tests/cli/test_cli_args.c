/*
 * Minimal unit tests for the pure C11 CLI argument parser and version helper.
 * These tests do not depend on any module implementation.
 */
#include "cli_args.h"

#include <stdio.h>
#include <string.h>

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                                                  \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (!(cond)) {                                                                               \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                          \
        }                                                                                            \
    } while (0)

#define CHECK_STR_EQ(actual, expected)                                                               \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (strcmp((actual), (expected)) != 0) {                                                     \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, (actual),           \
                    (expected));                                                                     \
        }                                                                                            \
    } while (0)

static int parse(char *const argv[], isp_eval_cli_options *opts, char *errbuf, size_t errcap)
{
    int argc = 0;

    while (argv[argc] != NULL) {
        ++argc;
    }
    return isp_eval_cli_parse_args(argc, argv, opts, errbuf, errcap);
}

static void test_version_and_help(void)
{
    isp_eval_cli_options opts;
    char errbuf[128];
    char *v1[] = {"isp_eval", "--version", NULL};
    char *v2[] = {"isp_eval", "-V", NULL};
    char *v3[] = {"isp_eval", "--version", "extra", NULL};
    char *h1[] = {"isp_eval", "--help", NULL};
    char *h2[] = {"isp_eval", "-h", NULL};
    char *h3[] = {"isp_eval", "help", NULL};
    char *h4[] = {"isp_eval", "--help", "extra", NULL};

    CHECK(parse(v1, &opts, errbuf, sizeof(errbuf)) == 0);
    CHECK(opts.command == ISP_EVAL_CLI_CMD_VERSION);
    CHECK(opts.manifest_path == NULL && opts.output_dir == NULL);
    CHECK(parse(v2, &opts, errbuf, sizeof(errbuf)) == 0);
    CHECK(opts.command == ISP_EVAL_CLI_CMD_VERSION);
    CHECK(parse(v3, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
    CHECK(errbuf[0] != '\0');

    CHECK(parse(h1, &opts, errbuf, sizeof(errbuf)) == 0);
    CHECK(opts.command == ISP_EVAL_CLI_CMD_HELP);
    CHECK(parse(h2, &opts, errbuf, sizeof(errbuf)) == 0);
    CHECK(opts.command == ISP_EVAL_CLI_CMD_HELP);
    CHECK(parse(h3, &opts, errbuf, sizeof(errbuf)) == 0);
    CHECK(opts.command == ISP_EVAL_CLI_CMD_HELP);
    CHECK(parse(h4, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);

    /* No arguments / bad command. */
    {
        char *none[] = {"isp_eval", NULL};
        char *bad[] = {"isp_eval", "verify", NULL};
        CHECK(parse(none, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "missing command") != NULL);
        CHECK(parse(bad, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "unknown command") != NULL);
    }
}

static void test_run_options(void)
{
    isp_eval_cli_options opts;
    char errbuf[128];

    {
        char *argv[] = {"isp_eval", "run", "--manifest", "case.ini", "--out", "result", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == 0);
        CHECK(opts.command == ISP_EVAL_CLI_CMD_RUN);
        CHECK_STR_EQ(opts.manifest_path, "case.ini");
        CHECK_STR_EQ(opts.output_dir, "result");
        CHECK(opts.crop_frame_offset == 0);
        CHECK(!opts.crop_frame_given);
    }
    {
        char *argv[] = {"isp_eval", "run", "--out", "result", "--manifest", "case.ini", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == 0);
        CHECK_STR_EQ(opts.manifest_path, "case.ini");
        CHECK_STR_EQ(opts.output_dir, "result");
    }
    {
        char *argv[] = {"isp_eval", "run", "--crop-frame", "7", "--out=result", "--manifest=case.ini", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == 0);
        CHECK_STR_EQ(opts.manifest_path, "case.ini");
        CHECK_STR_EQ(opts.output_dir, "result");
        CHECK(opts.crop_frame_offset == 7);
        CHECK(opts.crop_frame_given);
    }
    {
        char *argv[] = {"isp_eval", "run", "--manifest=x=y.ini", "--out", "a=b", "--crop-frame=0005", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == 0);
        CHECK_STR_EQ(opts.manifest_path, "x=y.ini");
        CHECK_STR_EQ(opts.output_dir, "a=b");
        CHECK(opts.crop_frame_offset == 5);
    }
    {
        char *argv[] = {"isp_eval", "run", "--manifest", "m.ini", "--out", "o", "--crop-frame", "4294967295", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == 0);
        CHECK(opts.crop_frame_offset == 4294967295u);
        CHECK(opts.crop_frame_given);
    }
}

static void test_usage_errors(void)
{
    isp_eval_cli_options opts;
    char errbuf[128];

    {
        char *argv[] = {"isp_eval", "run", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "missing required option '--manifest'") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "run", "--manifest", "m.ini", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "missing required option '--out'") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "run", "--out", "o", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "missing required option '--manifest'") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "run", "--manifest", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "requires a value") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "run", "--manifest", "m.ini", "--out", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "requires a value") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "run", "--manifest", "m.ini", "--out", "o", "--crop-frame", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "requires a value") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "run", "--manifest=", "--out", "o", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "non-empty value") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "run", "--manifest", "m.ini", "--out=", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "non-empty value") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "run", "--manifest", "m.ini", "--manifest", "n.ini", "--out", "o", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "more than once") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "run", "--manifest", "m.ini", "--out", "o", "--out", "p", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "more than once") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "run", "--manifest", "m.ini", "--out", "o", "--crop-frame", "1",
                        "--crop-frame", "2", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "more than once") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "run", "--manifest", "m.ini", "--out", "o", "--bogus", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "unknown option") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "run", "--manifest", "m.ini", "--out", "o", "extra", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "unexpected argument") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "run", "--manifest", "--out", "o", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
    }
    {
        char *argv[] = {"isp_eval", "run", "--manifest", "m.ini", "--out", "o", "--version", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "unknown option") != NULL);
    }
}

static void test_crop_frame_values(void)
{
    isp_eval_cli_options opts;
    char errbuf[128];
    static const char *const bad_values[] = {"", "-1", "+1", "0x10", "1.5", "12x", " 3", "3 ", "4294967296",
                                             "99999999999999999999"};
    size_t i;

    for (i = 0; i < sizeof(bad_values) / sizeof(bad_values[0]); ++i) {
        char *argv[] = {"isp_eval", "run", "--manifest", "m.ini", "--out", "o", "--crop-frame", (char *)bad_values[i],
                        NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "invalid --crop-frame") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "run", "--manifest", "m.ini", "--out", "o", "--crop-frame=", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "invalid --crop-frame") != NULL);
    }
}

static void test_error_buffer_and_version(void)
{
    isp_eval_cli_options opts;
    char tiny[4];
    char version[160];
    char version_tiny[5];
    char *bad[] = {"isp_eval", "run", NULL};

    memset(tiny, 'X', sizeof(tiny));
    CHECK(parse(bad, &opts, tiny, sizeof(tiny)) == ISP_EVAL_CLI_EXIT_USAGE);
    CHECK(tiny[sizeof(tiny) - 1] == '\0');
    CHECK(isp_eval_cli_parse_args(2, bad, NULL, NULL, 0) == ISP_EVAL_CLI_EXIT_USAGE);

    memset(version, 0, sizeof(version));
    isp_eval_cli_evaluator_version(version, sizeof(version));
    CHECK(strncmp(version, "isp-eval 0.4.0", 14) == 0);
    CHECK(strlen(version) > 0 && strlen(version) < sizeof(version));
    CHECK(ISP_EVAL_CLI_EXIT_OK == 0 && ISP_EVAL_CLI_EXIT_USAGE == 2 && ISP_EVAL_CLI_EXIT_INPUT == 3 &&
          ISP_EVAL_CLI_EXIT_EVALUATOR == 4);

    memset(version_tiny, 'X', sizeof(version_tiny));
    isp_eval_cli_evaluator_version(version_tiny, sizeof(version_tiny));
    CHECK(version_tiny[sizeof(version_tiny) - 1] == '\0');
    CHECK(strlen(version_tiny) == sizeof(version_tiny) - 1);
    isp_eval_cli_evaluator_version(NULL, 0);
}

int main(void)
{
    test_version_and_help();
    test_run_options();
    test_usage_errors();
    test_crop_frame_values();
    test_error_buffer_and_version();

    if (g_failures != 0) {
        fprintf(stderr, "cli args test: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    printf("cli args test: %d checks passed\n", g_checks);
    return 0;
}
