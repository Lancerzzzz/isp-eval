/*
 * Tests for the v0.6 CLI `report` subcommand: pure argument parsing plus
 * process-level routing. In a partial build without the HTML parser/image
 * libraries the CLI must exit 3 with an explicit missing-dependency error and
 * write no HTML; once those libraries are merged, a coherent input error for
 * a missing report directory (exit 3, no HTML) is accepted as well.
 */
#include "cli_args.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if !defined(_WIN32)
#include <sys/wait.h>
#endif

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
        if ((actual) == NULL || (expected) == NULL || strcmp((actual), (expected)) != 0) {           \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: expected [%s] got [%s]\n", __FILE__, __LINE__,              \
                    (expected) != NULL ? (expected) : "(null)",                                      \
                    (actual) != NULL ? (actual) : "(null)");                                         \
        }                                                                                            \
    } while (0)

#define REPORT_OUT_HTML "cli_report_out.html"
#define REPORT_OUT_FILE "cli_report_stdout.txt"
#define REPORT_ERR_FILE "cli_report_stderr.txt"

static int parse(char *const argv[], isp_eval_cli_options *opts, char *errbuf, size_t errcap)
{
    int argc = 0;

    while (argv[argc] != NULL) {
        ++argc;
    }
    return isp_eval_cli_parse_args(argc, argv, opts, errbuf, errcap);
}

static void test_report_args(void)
{
    isp_eval_cli_options opts;
    char errbuf[256];

    {
        char *argv[] = {"isp_eval", "report", "--input", "out_dir", "--out", "report.html", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == 0);
        CHECK(opts.command == ISP_EVAL_CLI_CMD_REPORT);
        CHECK_STR_EQ(opts.input_dir, "out_dir");
        CHECK_STR_EQ(opts.output_dir, "report.html");
        CHECK(opts.manifest_path == NULL);
    }
    {
        char *argv[] = {"isp_eval", "report", "--out=report.html", "--input=out_dir", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == 0);
        CHECK(opts.command == ISP_EVAL_CLI_CMD_REPORT);
        CHECK_STR_EQ(opts.input_dir, "out_dir");
        CHECK_STR_EQ(opts.output_dir, "report.html");
    }
    {
        char *argv[] = {"isp_eval", "report", "--input=dir=with=equals", "--out", "a=b.html", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == 0);
        CHECK_STR_EQ(opts.input_dir, "dir=with=equals");
        CHECK_STR_EQ(opts.output_dir, "a=b.html");
    }
    {
        char *argv[] = {"isp_eval", "report", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "missing required option '--input'") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "report", "--input", "out_dir", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "missing required option '--out'") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "report", "--out", "report.html", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "missing required option '--input'") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "report", "--input", "a", "--input", "b", "--out", "r.html", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "more than once") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "report", "--input", "a", "--out", "r.html", "--out", "s.html", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "more than once") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "report", "--input", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "requires a value") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "report", "--input=", "--out", "r.html", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "non-empty value") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "report", "--input", "a", "--out", "r.html", "--manifest", "m.ini", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "unknown option") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "report", "--input", "a", "--out", "r.html", "--crop-frame", "0", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "unknown option") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "report", "--input", "a", "--out", "r.html", "extra", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "unexpected argument") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "run", "--manifest", "m.ini", "--out", "o", "--input", "dir", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "unknown option") != NULL);
    }
    {
        char *argv[] = {"isp_eval", "trace", "--manifest", "m.ini", "--out", "o", "--input", "dir", NULL};
        CHECK(parse(argv, &opts, errbuf, sizeof(errbuf)) == ISP_EVAL_CLI_EXIT_USAGE);
        CHECK(strstr(errbuf, "unknown option") != NULL);
    }
}

static int normalize_system_status(int raw)
{
#if defined(_WIN32)
    return raw;
#else
    if (raw == -1) {
        return -1;
    }
    if (WIFEXITED(raw)) {
        return WEXITSTATUS(raw);
    }
    return -1;
#endif
}

static int read_capture(const char *path, char *buffer, size_t capacity)
{
    FILE *fp;
    size_t used = 0;

    if (buffer == NULL || capacity == 0u) {
        return -1;
    }
    buffer[0] = '\0';
    fp = fopen(path, "rb");
    if (fp == NULL) {
        return -1;
    }
    while (used + 1u < capacity) {
        size_t got = fread(buffer + used, 1u, capacity - 1u - used, fp);
        if (got == 0u) {
            break;
        }
        used += got;
    }
    buffer[used] = '\0';
    (void)fclose(fp);
    return (int)used;
}

static int run_cli(const char *exe, const char *args, char *out, size_t out_size, char *err, size_t err_size)
{
    char command[2048];
    int written;
    int raw;

    (void)remove(REPORT_OUT_FILE);
    (void)remove(REPORT_ERR_FILE);
#if defined(_WIN32)
    written = snprintf(command, sizeof(command), "\"\"%s\" %s > \"%s\" 2> \"%s\"\"", exe, args, REPORT_OUT_FILE,
                       REPORT_ERR_FILE);
#else
    written = snprintf(command, sizeof(command), "\"%s\" %s > \"%s\" 2> \"%s\"", exe, args, REPORT_OUT_FILE,
                       REPORT_ERR_FILE);
#endif
    CHECK(written > 0 && (size_t)written < sizeof(command));
    if (written <= 0 || (size_t)written >= sizeof(command)) {
        return -1;
    }
    raw = system(command);
    (void)read_capture(REPORT_OUT_FILE, out, out_size);
    (void)read_capture(REPORT_ERR_FILE, err, err_size);
    (void)remove(REPORT_OUT_FILE);
    (void)remove(REPORT_ERR_FILE);
    return normalize_system_status(raw);
}

int main(int argc, char **argv)
{
    const char *exe;
    char out[4096];
    char err[4096];
    int code;
    FILE *probe;

    test_report_args();

    if (argc != 2 || argv[1] == NULL || argv[1][0] == '\0') {
        fprintf(stderr, "usage: %s <path-to-isp_eval>\n", (argc > 0 && argv[0] != NULL) ? argv[0] : "test");
        return 2;
    }
    exe = argv[1];
    (void)remove(REPORT_OUT_HTML);

    code = run_cli(exe, "--help", out, sizeof(out), err, sizeof(err));
    CHECK(code == 0);
    CHECK(strstr(out, "report --input") != NULL);
    CHECK(strstr(out, "--input") != NULL);

    code = run_cli(exe, "report", out, sizeof(out), err, sizeof(err));
    CHECK(code == 2);
    CHECK(strstr(err, "missing required option") != NULL);

    code = run_cli(exe, "report --input definitely_missing_report_dir", out, sizeof(out), err, sizeof(err));
    CHECK(code == 2);
    CHECK(strstr(err, "missing required option") != NULL);

    code = run_cli(exe, "report --input definitely_missing_report_dir --out " REPORT_OUT_HTML " --manifest x.ini",
                   out, sizeof(out), err, sizeof(err));
    CHECK(code == 2);
    CHECK(strstr(err, "unknown option") != NULL);

    code = run_cli(exe, "report --input definitely_missing_report_dir --out " REPORT_OUT_HTML, out, sizeof(out), err,
                   sizeof(err));
    if (code != 3) {
        fprintf(stderr, "report unavailable case: exit=%d expected=3 stderr=[%s]\n", code, err);
    }
    CHECK(code == 3);
    CHECK(strstr(err, "isp_eval: error:") != NULL);
    CHECK(strstr(err, "HTML report generation is not available in this build") != NULL ||
          strstr(err, "report '") != NULL);
    probe = fopen(REPORT_OUT_HTML, "rb");
    CHECK(probe == NULL);
    if (probe != NULL) {
        (void)fclose(probe);
    }
    (void)remove(REPORT_OUT_HTML);

    if (g_failures != 0) {
        fprintf(stderr, "cli report test: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    printf("cli report test: %d checks passed\n", g_checks);
    return 0;
}
