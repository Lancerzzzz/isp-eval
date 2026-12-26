/*
 * Process-level CLI regression for the additive v0.3 module ids
 * (obc / lsc / crosstalk / false_color / pfc). Schema-1 manifests naming the
 * new ids must be accepted; when the optional module library is not provided
 * the CLI must report it as unavailable (exit 3, no report) and must never
 * treat an unimplemented module as success. Existing modules must still
 * dispatch when the optional v0.3 directories are absent.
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

#define CLI_V03_MANIFEST "cli_v03_manifest.ini"
#define CLI_V03_OUT_DIR "cli_v03_out"
#define CLI_V03_OUT_FILE "cli_v03_stdout.txt"
#define CLI_V03_ERR_FILE "cli_v03_stderr.txt"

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

static bool write_manifest(const char *path, const char *module_token)
{
    static const char *const fmt =
        "[manifest]\n"
        "schema = 1\n"
        "provenance = synthetic_selfcheck\n"
        "case_id = v03_%s\n"
        "\n"
        "[case]\n"
        "module = %s\n"
        "scene = v03_contract\n"
        "source_id = contract-fixture\n"
        "source_frames = frame 0\n"
        "exposure_group = single\n"
        "arm_a_config = module=off\n"
        "arm_b_config = module=on\n"
        "switch_confirmed = yes\n"
        "start_frame = 0\n"
        "frame_count = 1\n"
        "warmup_frames = 0\n"
        "\n"
        "[arm_a]\n"
        "path = missing_off.nv12\n"
        "format = nv12\n"
        "width = 4\n"
        "height = 4\n"
        "frames = 1\n"
        "stride_y = 4\n"
        "stride_uv = 4\n"
        "range = limited\n"
        "matrix = bt709\n"
        "\n"
        "[arm_b]\n"
        "path = missing_on.nv12\n"
        "format = nv12\n"
        "width = 4\n"
        "height = 4\n"
        "frames = 1\n"
        "stride_y = 4\n"
        "stride_uv = 4\n"
        "range = limited\n"
        "matrix = bt709\n"
        "\n"
        "[roi.target]\n"
        "x = 0\n"
        "y = 0\n"
        "width = 2\n"
        "height = 2\n"
        "role = primary\n"
        "\n"
        "[roi.guard]\n"
        "x = 2\n"
        "y = 2\n"
        "width = 2\n"
        "height = 2\n"
        "role = guard\n";
    char text[2048];
    int written;
    FILE *fp;
    bool ok;

    written = snprintf(text, sizeof(text), fmt, module_token, module_token);
    if (written <= 0 || (size_t)written >= sizeof(text)) {
        return false;
    }
    fp = fopen(path, "wb");
    if (fp == NULL) {
        return false;
    }
    ok = fwrite(text, 1, (size_t)written, fp) == (size_t)written;
    if (fclose(fp) != 0) {
        ok = false;
    }
    return ok;
}

static void cleanup_artifacts(void)
{
    (void)remove(CLI_V03_MANIFEST);
    (void)remove(CLI_V03_OUT_FILE);
    (void)remove(CLI_V03_ERR_FILE);
    (void)remove(CLI_V03_OUT_DIR "/summary.txt");
    (void)remove(CLI_V03_OUT_DIR);
}

static void run_module_case(const char *exe, const char *module_token)
{
    char command[2048];
    char out[4096];
    char err[4096];
    int written;
    int raw;
    int code;
    int out_len;
    int err_len;
    FILE *summary;

    cleanup_artifacts();
    CHECK(write_manifest(CLI_V03_MANIFEST, module_token));
#if defined(_WIN32)
    written = snprintf(command, sizeof(command), "\"\"%s\" run --manifest %s --out %s > \"%s\" 2> \"%s\"\"", exe,
                       CLI_V03_MANIFEST, CLI_V03_OUT_DIR, CLI_V03_OUT_FILE, CLI_V03_ERR_FILE);
#else
    written = snprintf(command, sizeof(command), "\"%s\" run --manifest %s --out %s > %s 2> %s", exe,
                       CLI_V03_MANIFEST, CLI_V03_OUT_DIR, CLI_V03_OUT_FILE, CLI_V03_ERR_FILE);
#endif
    CHECK(written > 0 && (size_t)written < sizeof(command));
    if (written <= 0 || (size_t)written >= sizeof(command)) {
        cleanup_artifacts();
        return;
    }
    raw = system(command);
    code = normalize_system_status(raw);
    out_len = read_capture(CLI_V03_OUT_FILE, out, sizeof(out));
    err_len = read_capture(CLI_V03_ERR_FILE, err, sizeof(err));

    if (code != 3 || out_len < 0 || err_len < 0) {
        fprintf(stderr, "case module=%s\n  exit=%d expected=3\n  stdout=[%s]\n  stderr=[%s]\n", module_token,
                code, out, err);
    }
    CHECK(code == 3);
    CHECK(out_len >= 0 && err_len >= 0);
    CHECK(strstr(err, "isp_eval: error:") != NULL);
    CHECK(strstr(err, "invalid module") == NULL);
    {
        bool unavailable = strstr(err, "is not available in this build") != NULL;
        bool open_failed = strstr(err, "open arm_a") != NULL;
        if (!unavailable && !open_failed) {
            fprintf(stderr, "case module=%s: expected unavailable or open arm_a, stderr=[%s]\n", module_token,
                    err);
        }
        CHECK(unavailable || open_failed);
        if (unavailable) {
            CHECK(strstr(err, module_token) != NULL);
        }
    }

    summary = fopen(CLI_V03_OUT_DIR "/summary.txt", "rb");
    CHECK(summary == NULL);
    if (summary != NULL) {
        (void)fclose(summary);
    }
    cleanup_artifacts();
}

int main(int argc, char **argv)
{
    static const char *const v03_modules[] = {"obc", "lsc", "crosstalk", "false_color", "pfc"};
    const char *exe;
    size_t i;

    if (argc != 2 || argv[1] == NULL || argv[1][0] == '\0') {
        fprintf(stderr, "usage: %s <path-to-isp_eval>\n", (argc > 0 && argv[0] != NULL) ? argv[0] : "test");
        return 2;
    }
    exe = argv[1];

    for (i = 0; i < sizeof(v03_modules) / sizeof(v03_modules[0]); ++i) {
        run_module_case(exe, v03_modules[i]);
    }
    /* Existing module must remain usable even when no v0.3 module library exists. */
    run_module_case(exe, "3dnr");

    if (g_failures != 0) {
        fprintf(stderr, "cli v0.3 modules test: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    printf("cli v0.3 modules test: %d checks passed\n", g_checks);
    return 0;
}
