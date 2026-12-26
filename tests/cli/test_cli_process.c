/*
 * Minimal process-level tests for the isp_eval CLI: real executable invocation
 * through the standard C system() function, checking exit codes and stdout /
 * stderr messages for version, help, usage errors and honest input errors.
 *
 * These tests pass in both partial builds (missing W2/W5-W8 targets: `run`
 * exits 3 with an explicit unsupported-build error) and full builds (missing
 * manifest exits 3 through the manifest loader). Full-chain report checks are
 * intentionally left to the later integration/QA task.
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
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                          \
        }                                                                                            \
    } while (0)

#define CLI_PROCESS_MISSING_OUT_DIR "cli_process_missing_out"
#define CLI_PROCESS_OUT_FILE "cli_process_stdout.txt"
#define CLI_PROCESS_ERR_FILE "cli_process_stderr.txt"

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

static void run_and_check(const char *exe, const char *args, int expected_exit, const char *expect_stdout,
                          const char *expect_stderr)
{
    char command[2048];
    char out[4096];
    char err[4096];
    int written;
    int raw;
    int code;
    int out_len;
    int err_len;

    (void)remove(CLI_PROCESS_OUT_FILE);
    (void)remove(CLI_PROCESS_ERR_FILE);
#if defined(_WIN32)
    /* cmd /c strips the outer quote pair when the command starts with a quote. */
    written = snprintf(command, sizeof(command), "\"\"%s\" %s > \"%s\" 2> \"%s\"\"", exe, args,
                       CLI_PROCESS_OUT_FILE, CLI_PROCESS_ERR_FILE);
#else
    written = snprintf(command, sizeof(command), "\"%s\" %s > \"%s\" 2> \"%s\"", exe, args, CLI_PROCESS_OUT_FILE,
                       CLI_PROCESS_ERR_FILE);
#endif
    CHECK(written > 0 && (size_t)written < sizeof(command));
    if (written <= 0 || (size_t)written >= sizeof(command)) {
        return;
    }
    raw = system(command);
    code = normalize_system_status(raw);
    out_len = read_capture(CLI_PROCESS_OUT_FILE, out, sizeof(out));
    err_len = read_capture(CLI_PROCESS_ERR_FILE, err, sizeof(err));

    if (code != expected_exit) {
        fprintf(stderr, "case args: [%s]\n  exit=%d expected=%d\n  stdout=[%s]\n  stderr=[%s]\n", args, code,
                expected_exit, out, err);
    }
    CHECK(code == expected_exit);
    CHECK(out_len >= 0 && err_len >= 0);
    if (expect_stdout != NULL) {
        CHECK(strstr(out, expect_stdout) != NULL);
    }
    if (expect_stderr != NULL) {
        CHECK(strstr(err, expect_stderr) != NULL);
    }
    (void)remove(CLI_PROCESS_OUT_FILE);
    (void)remove(CLI_PROCESS_ERR_FILE);
}

int main(int argc, char **argv)
{
    const char *exe;
    FILE *summary;

    if (argc != 2 || argv[1] == NULL || argv[1][0] == '\0') {
        fprintf(stderr, "usage: %s <path-to-isp_eval>\n", (argc > 0 && argv[0] != NULL) ? argv[0] : "test");
        return 2;
    }
    exe = argv[1];

    run_and_check(exe, "--version", 0, "isp-eval 0.7.0", NULL);
    run_and_check(exe, "--version", 0, "contract 1", NULL);
    run_and_check(exe, "--help", 0, "Usage:", NULL);
    run_and_check(exe, "--help", 0, "--manifest", NULL);
    run_and_check(exe, "--help", 0, "--crop-frame", NULL);

    run_and_check(exe, "", 2, NULL, "missing command");
    run_and_check(exe, "unknown-command", 2, NULL, "unknown command");
    run_and_check(exe, "run", 2, NULL, "missing required option");
    run_and_check(exe, "run --manifest", 2, NULL, "requires a value");
    run_and_check(exe, "run --manifest case.ini", 2, NULL, "missing required option");
    run_and_check(exe, "run --manifest case.ini --out result --crop-frame not-a-number", 2, NULL,
                  "invalid --crop-frame");
    run_and_check(exe, "run --manifest case.ini --out result --crop-frame 4294967296", 2, NULL,
                  "invalid --crop-frame");
    run_and_check(exe, "run --manifest case.ini --out result --bogus", 2, NULL, "unknown option");

    run_and_check(exe, "run --manifest definitely_missing_manifest.ini --out " CLI_PROCESS_MISSING_OUT_DIR, 3, NULL,
                  "isp_eval: error:");
    summary = fopen(CLI_PROCESS_MISSING_OUT_DIR "/summary.txt", "rb");
    CHECK(summary == NULL);
    if (summary != NULL) {
        (void)fclose(summary);
    }

    if (g_failures != 0) {
        fprintf(stderr, "cli process test: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    printf("cli process test: %d checks passed\n", g_checks);
    return 0;
}
