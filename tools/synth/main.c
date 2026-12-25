#include "synth.h"

#include <stdio.h>
#include <string.h>

static void print_usage(FILE *out)
{
    (void)fprintf(out,
                  "Usage: isp_eval_synth --out <dir>\n"
                  "\n"
                  "Generate deterministic synthetic self-check cases (schema 1,\n"
                  "provenance = synthetic_selfcheck) for isp-eval. This tool is a\n"
                  "sample generator only; it does not run an ISP and its output must\n"
                  "never be reported as real-device ISP quality evidence.\n"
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
            (void)printf("isp_eval_synth %s (synthetic self-check generator, not an ISP)\n",
                         isp_eval_synth_version());
            return 0;
        }
        if (strcmp(arg, "--out") == 0) {
            if (out_dir != NULL) {
                (void)fprintf(stderr, "isp_eval_synth: --out specified more than once\n");
                return 2;
            }
            if (i + 1 >= argc) {
                (void)fprintf(stderr, "isp_eval_synth: --out requires a directory argument\n");
                return 2;
            }
            out_dir = argv[++i];
            if (out_dir[0] == '\0') {
                (void)fprintf(stderr, "isp_eval_synth: --out directory must not be empty\n");
                return 2;
            }
        } else if (strncmp(arg, "--out=", 6) == 0) {
            if (out_dir != NULL) {
                (void)fprintf(stderr, "isp_eval_synth: --out specified more than once\n");
                return 2;
            }
            out_dir = arg + 6;
            if (out_dir[0] == '\0') {
                (void)fprintf(stderr, "isp_eval_synth: --out directory must not be empty\n");
                return 2;
            }
        } else {
            (void)fprintf(stderr, "isp_eval_synth: unknown argument '%s'\n", arg);
            print_usage(stderr);
            return 2;
        }
    }

    if (out_dir == NULL) {
        (void)fprintf(stderr, "isp_eval_synth: missing required --out <dir>\n");
        print_usage(stderr);
        return 2;
    }

    {
        char err[512];
        int rc = isp_eval_synth_generate(out_dir, err, sizeof(err));
        if (rc != 0) {
            (void)fprintf(stderr, "isp_eval_synth: error: %s\n", err[0] != '\0' ? err : "generation failed");
            return 1;
        }
    }
    (void)printf("isp_eval_synth: wrote %u synthetic self-check cases to %s (synthetic_selfcheck; not real ISP output)\n",
                 (unsigned)isp_eval_synth_case_count(), out_dir);
    return 0;
}
