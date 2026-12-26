/*
 * Process-level CLI regression for the additive v0.4 target-referenced
 * offline module ids. Schema-1 manifests using existing primary/guard ROIs,
 * single-frame or two-frame NV12 arms and existing ref.full_color /
 * ref.color_chart / ref.dark+ref.bright target references must be accepted.
 * When the optional module library is absent the CLI must report it as
 * unavailable (exit 3, no report) and never treat it as success.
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

#define CLI_V04_MANIFEST "cli_v04_manifest.ini"
#define CLI_V04_OUT_DIR "cli_v04_out"
#define CLI_V04_OUT_FILE "cli_v04_stdout.txt"
#define CLI_V04_ERR_FILE "cli_v04_stderr.txt"

typedef struct v04_case {
    const char *token;
    const char *primary_roi;
    const char *guard_roi;
    const char *ref_sections;
    int frame_count;
} v04_case;

static const v04_case g_cases[] = {
    {"color_to_gray", "color_bars", "gray_steps",
     "[ref.full_color]\nvalid = yes\npath = ref_full.ppm\nformat = ppm\nwidth = 4\nheight = 4\nframes = 1\n",
     1},
    {"hsv", "color_chart", "neutral_guard",
     "[ref.color_chart]\nvalid = yes\npath = ref_chart.ppm\nformat = ppm\nwidth = 4\nheight = 2\nframes = 1\n"
     "chart_cols = 2\nchart_rows = 1\nchart_inset = 0\n",
     1},
    {"saturation", "color_patches", "neutral_guard",
     "[ref.color_chart]\nvalid = yes\npath = ref_chart.ppm\nformat = ppm\nwidth = 4\nheight = 2\nframes = 1\n"
     "chart_cols = 2\nchart_rows = 1\nchart_inset = 0\n",
     1},
    {"contrast_brightness", "tone_steps", "detail_guard",
     "[ref.full_color]\nvalid = yes\npath = ref_full.ppm\nformat = ppm\nwidth = 4\nheight = 4\nframes = 1\n",
     1},
    {"gamma", "gray_ramp", "color_guard",
     "[ref.full_color]\nvalid = yes\npath = ref_full.ppm\nformat = ppm\nwidth = 4\nheight = 4\nframes = 1\n",
     1},
    {"adaptive_gamma", "scene_target", "flicker_guard",
     "[ref.dark]\nvalid = yes\npath = ref_dark.ppm\nformat = ppm\nwidth = 4\nheight = 4\nframes = 1\n"
     "[ref.bright]\nvalid = yes\npath = ref_bright.ppm\nformat = ppm\nwidth = 4\nheight = 4\nframes = 1\n",
     2},
    {"color_transform", "color_bars", "range_guard",
     "[ref.full_color]\nvalid = yes\npath = ref_full.ppm\nformat = ppm\nwidth = 4\nheight = 4\nframes = 1\n",
     1},
    {"dehaze", "haze_region", "detail_guard",
     "[ref.full_color]\nvalid = yes\npath = ref_full.ppm\nformat = ppm\nwidth = 4\nheight = 4\nframes = 1\n",
     1},
    {"temperature_compensation", "scene_target", "color_guard",
     "[ref.full_color]\nvalid = yes\npath = ref_full.ppm\nformat = ppm\nwidth = 4\nheight = 4\nframes = 1\n",
     2},
};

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

static bool write_manifest(const char *path, const v04_case *c)
{
    char text[4096];
    int written;
    FILE *fp;
    bool ok;

    written = snprintf(text, sizeof(text),
                       "[manifest]\n"
                       "schema = 1\n"
                       "provenance = synthetic_selfcheck\n"
                       "case_id = v04_%s\n"
                       "\n[case]\n"
                       "module = %s\n"
                       "scene = v04_contract\n"
                       "source_id = contract-fixture\n"
                       "source_frames = frame 0\n"
                       "exposure_group = single\n"
                       "arm_a_config = module=off\n"
                       "arm_b_config = module=on\n"
                       "switch_confirmed = yes\n"
                       "start_frame = 0\n"
                       "frame_count = %d\n"
                       "warmup_frames = 0\n"
                       "\n[arm_a]\n"
                       "path = missing_off.nv12\n"
                       "format = nv12\n"
                       "width = 4\n"
                       "height = 4\n"
                       "frames = %d\n"
                       "stride_y = 4\n"
                       "stride_uv = 4\n"
                       "range = limited\n"
                       "matrix = bt709\n"
                       "\n[arm_b]\n"
                       "path = missing_on.nv12\n"
                       "format = nv12\n"
                       "width = 4\n"
                       "height = 4\n"
                       "frames = %d\n"
                       "stride_y = 4\n"
                       "stride_uv = 4\n"
                       "range = limited\n"
                       "matrix = bt709\n"
                       "\n[roi.%s]\n"
                       "x = 0\n"
                       "y = 0\n"
                       "width = 2\n"
                       "height = 2\n"
                       "role = primary\n"
                       "\n[roi.%s]\n"
                       "x = 2\n"
                       "y = 2\n"
                       "width = 2\n"
                       "height = 2\n"
                       "role = guard\n"
                       "\n%s",
                       c->token, c->token, c->frame_count, c->frame_count, c->frame_count, c->primary_roi,
                       c->guard_roi, c->ref_sections);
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
    (void)remove(CLI_V04_MANIFEST);
    (void)remove(CLI_V04_OUT_FILE);
    (void)remove(CLI_V04_ERR_FILE);
    (void)remove(CLI_V04_OUT_DIR "/summary.txt");
    (void)remove(CLI_V04_OUT_DIR);
}

static void run_module_case(const char *exe, const v04_case *c)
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
    CHECK(write_manifest(CLI_V04_MANIFEST, c));
#if defined(_WIN32)
    written = snprintf(command, sizeof(command), "\"\"%s\" run --manifest %s --out %s > \"%s\" 2> \"%s\"\"", exe,
                       CLI_V04_MANIFEST, CLI_V04_OUT_DIR, CLI_V04_OUT_FILE, CLI_V04_ERR_FILE);
#else
    written = snprintf(command, sizeof(command), "\"%s\" run --manifest %s --out %s > %s 2> %s", exe,
                       CLI_V04_MANIFEST, CLI_V04_OUT_DIR, CLI_V04_OUT_FILE, CLI_V04_ERR_FILE);
#endif
    CHECK(written > 0 && (size_t)written < sizeof(command));
    if (written <= 0 || (size_t)written >= sizeof(command)) {
        cleanup_artifacts();
        return;
    }
    raw = system(command);
    code = normalize_system_status(raw);
    out_len = read_capture(CLI_V04_OUT_FILE, out, sizeof(out));
    err_len = read_capture(CLI_V04_ERR_FILE, err, sizeof(err));

    if (code != 3 || out_len < 0 || err_len < 0) {
        fprintf(stderr, "case module=%s\n  exit=%d expected=3\n  stdout=[%s]\n  stderr=[%s]\n", c->token, code,
                out, err);
    }
    CHECK(code == 3);
    CHECK(out_len >= 0 && err_len >= 0);
    CHECK(strstr(err, "isp_eval: error:") != NULL);
    CHECK(strstr(err, "invalid module") == NULL);
    {
        bool unavailable = strstr(err, "is not available in this build") != NULL;
        bool open_failed = strstr(err, "open arm_a") != NULL;
        if (!unavailable && !open_failed) {
            fprintf(stderr, "case module=%s: expected unavailable or open arm_a, stderr=[%s]\n", c->token,
                    err);
        }
        CHECK(unavailable || open_failed);
        if (unavailable) {
            CHECK(strstr(err, c->token) != NULL);
        }
    }

    summary = fopen(CLI_V04_OUT_DIR "/summary.txt", "rb");
    CHECK(summary == NULL);
    if (summary != NULL) {
        (void)fclose(summary);
    }
    cleanup_artifacts();
}

int main(int argc, char **argv)
{
    const char *exe;
    size_t i;

    if (argc != 2 || argv[1] == NULL || argv[1][0] == '\0') {
        fprintf(stderr, "usage: %s <path-to-isp_eval>\n", (argc > 0 && argv[0] != NULL) ? argv[0] : "test");
        return 2;
    }
    exe = argv[1];

    for (i = 0; i < sizeof(g_cases) / sizeof(g_cases[0]); ++i) {
        run_module_case(exe, &g_cases[i]);
    }
    {
        static const v04_case old_case = {
            "3dnr", "wall", "moving", "", 2};
        run_module_case(exe, &old_case);
    }

    if (g_failures != 0) {
        fprintf(stderr, "cli v0.4 modules test: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    printf("cli v0.4 modules test: %d checks passed\n", g_checks);
    return 0;
}
