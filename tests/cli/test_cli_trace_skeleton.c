/*
 * Process-level self-test for the independent `trace` CLI routing skeleton.
 * In this batch no parser/runner target is linked: valid trace arguments must
 * exit 3 with an explicit unavailable-library error and write no report. The
 * test also accepts a future runner's coherent input error after trace_io is
 * integrated, while still requiring exit 3 and no fake report.
 */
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
            (void)fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                    \
        }                                                                                            \
    } while (0)

#define TRACE_OUT_DIR "cli_trace_work_out"
#define TRACE_OUT_FILE "cli_trace_stdout.txt"
#define TRACE_ERR_FILE "cli_trace_stderr.txt"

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

    if (buffer == NULL || capacity == 0) {
        return -1;
    }
    buffer[0] = '\0';
    fp = fopen(path, "rb");
    if (fp == NULL) {
        return -1;
    }
    while (used + 1 < capacity) {
        size_t got = fread(buffer + used, 1, capacity - 1 - used, fp);
        if (got == 0) {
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

    (void)remove(TRACE_OUT_FILE);
    (void)remove(TRACE_ERR_FILE);
#if defined(_WIN32)
    written = snprintf(command, sizeof(command), "\"\"%s\" %s > \"%s\" 2> \"%s\"\"", exe, args, TRACE_OUT_FILE,
                       TRACE_ERR_FILE);
#else
    written = snprintf(command, sizeof(command), "\"%s\" %s > \"%s\" 2> \"%s\"", exe, args, TRACE_OUT_FILE,
                       TRACE_ERR_FILE);
#endif
    CHECK(written > 0 && (size_t)written < sizeof(command));
    if (written <= 0 || (size_t)written >= sizeof(command)) {
        return -1;
    }
    raw = system(command);
    (void)read_capture(TRACE_OUT_FILE, out, out_size);
    (void)read_capture(TRACE_ERR_FILE, err, err_size);
    (void)remove(TRACE_OUT_FILE);
    (void)remove(TRACE_ERR_FILE);
    return normalize_system_status(raw);
}

static void check_usage_error(const char *exe, const char *args, const char *needle)
{
    char out[4096];
    char err[4096];
    int code = run_cli(exe, args, out, sizeof(out), err, sizeof(err));

    if (code != 2) {
        (void)fprintf(stderr, "trace usage case [%s]: exit=%d expected=2 stderr=[%s]\n", args, code, err);
    }
    CHECK(code == 2);
    CHECK(strstr(err, needle) != NULL);
}

int main(int argc, char **argv)
{
    const char *exe;
    char out[4096];
    char err[4096];
    int code;
    FILE *fake_report;

    if (argc != 2 || argv[1] == NULL || argv[1][0] == '\0') {
        (void)fprintf(stderr, "usage: %s <path-to-isp_eval>\n", (argc > 0 && argv[0] != NULL) ? argv[0] : "test");
        return 2;
    }
    exe = argv[1];

    (void)remove(TRACE_OUT_DIR "/summary.txt");
    (void)remove(TRACE_OUT_DIR "/metrics.csv");

    code = run_cli(exe, "--help", out, sizeof(out), err, sizeof(err));
    CHECK(code == 0);
    CHECK(strstr(out, "trace --manifest") != NULL);
    code = run_cli(exe, "--version", out, sizeof(out), err, sizeof(err));
    CHECK(code == 0);
    CHECK(strstr(out, "isp-eval 0.6.0") != NULL);

    check_usage_error(exe, "trace", "missing required option");
    check_usage_error(exe, "trace --manifest trace_example.ini", "missing required option");
    check_usage_error(exe, "trace --out " TRACE_OUT_DIR, "missing required option");
    check_usage_error(exe, "trace --manifest trace_example.ini --out " TRACE_OUT_DIR " --crop-frame 0",
                      "unknown option");
    check_usage_error(exe, "trace --manifest a.ini --manifest b.ini --out " TRACE_OUT_DIR, "more than once");
    check_usage_error(exe, "trace --manifest= --out " TRACE_OUT_DIR, "non-empty value");
    check_usage_error(exe, "trace --manifest trace_example.ini --out " TRACE_OUT_DIR " extra", "unexpected argument");

    code = run_cli(exe, "trace --manifest definitely_missing_trace.ini --out " TRACE_OUT_DIR, out, sizeof(out), err,
                   sizeof(err));
    if (code != 3) {
        (void)fprintf(stderr, "trace unavailable case: exit=%d expected=3 stderr=[%s]\n", code, err);
    }
    CHECK(code == 3);
    CHECK(strstr(err, "trace evaluation is not available in this build") != NULL || strstr(err, "trace '") != NULL);
    CHECK(strstr(err, "isp_eval: error:") != NULL);
    fake_report = fopen(TRACE_OUT_DIR "/summary.txt", "rb");
    CHECK(fake_report == NULL);
    if (fake_report != NULL) {
        (void)fclose(fake_report);
    }
    fake_report = fopen(TRACE_OUT_DIR "/metrics.csv", "rb");
    CHECK(fake_report == NULL);
    if (fake_report != NULL) {
        (void)fclose(fake_report);
    }

    if (g_failures != 0) {
        (void)fprintf(stderr, "cli trace skeleton test: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    (void)printf("cli trace skeleton test: %d checks passed\n", g_checks);
    return 0;
}
