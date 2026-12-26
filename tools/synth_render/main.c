#include "synth_render.h"

#include <stdio.h>
#include <string.h>

static void print_usage(FILE *out)
{
    (void)fprintf(out,
                  "Usage: isp_eval_synth_render --out <dir>\n"
                  "\n"
                  "Generate deterministic v0.4 target-referenced synthetic self-check\n"
                  "cases (schema 1, provenance = synthetic_selfcheck) for isp-eval:\n"
                  "color_to_gray, hsv, saturation, contrast_brightness, gamma,\n"
                  "adaptive_gamma, color_transform, dehaze and temperature_compensation\n"
                  "(27 cases = 9 modules x positive/sidefx/nochange). This tool is a\n"
                  "sample generator only; it does not run an ISP, does not consult any\n"
                  "analyzer output and its output must never be reported as real-device\n"
                  "ISP quality evidence.\n"
                  "\n"
                  "Options:\n"
                  "  --out <dir>    output directory (writes <dir>/<case_id>/...)\n"
                  "  --out=<dir>    same as --out <dir>\n"
                  "  --help, -h     show this help\n"
                  "  --version      show generator version\n");
}

int main(int argc, char **argv)
{
    const char *out_dir = NULL;
    int i;

    for (i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0) {
            print_usage(stdout);
            return 0;
        }
        if (strcmp(arg, "--version") == 0) {
            (void)printf("isp_eval_synth_render %s (synthetic self-check generator, not an ISP)\n",
                         isp_eval_synth_render_version());
            return 0;
        }
        if (strcmp(arg, "--out") == 0) {
            if (out_dir != NULL) {
                (void)fprintf(stderr, "isp_eval_synth_render: --out specified more than once\n");
                return 2;
            }
            if (i + 1 >= argc) {
                (void)fprintf(stderr, "isp_eval_synth_render: --out requires a directory argument\n");
                return 2;
            }
            out_dir = argv[++i];
            if (out_dir[0] == '\0') {
                (void)fprintf(stderr, "isp_eval_synth_render: --out directory must not be empty\n");
                return 2;
            }
        } else if (strncmp(arg, "--out=", 6) == 0) {
            if (out_dir != NULL) {
                (void)fprintf(stderr, "isp_eval_synth_render: --out specified more than once\n");
                return 2;
            }
            out_dir = arg + 6;
            if (out_dir[0] == '\0') {
                (void)fprintf(stderr, "isp_eval_synth_render: --out directory must not be empty\n");
                return 2;
            }
        } else {
            (void)fprintf(stderr, "isp_eval_synth_render: unknown argument '%s'\n", arg);
            print_usage(stderr);
            return 2;
        }
    }

    if (out_dir == NULL) {
        (void)fprintf(stderr, "isp_eval_synth_render: missing required --out <dir>\n");
        print_usage(stderr);
        return 2;
    }

    {
        char err[512];
        int rc;

        err[0] = '\0';
        rc = isp_eval_synth_render_generate(out_dir, err, sizeof(err));
        if (rc != 0) {
            (void)fprintf(stderr, "isp_eval_synth_render: error: %s\n",
                          err[0] != '\0' ? err : "generation failed");
            return 1;
        }
    }
    (void)printf("isp_eval_synth_render: wrote %u synthetic self-check cases to %s (synthetic_selfcheck; not real ISP output)\n",
                 (unsigned)isp_eval_synth_render_case_count(), out_dir);
    return 0;
}
