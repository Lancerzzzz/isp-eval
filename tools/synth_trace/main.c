#include "synth_trace.h"

#include <stdio.h>
#include <string.h>

static void print_usage(FILE *out)
{
    (void)fprintf(out,
                  "Usage: isp_eval_synth_trace --out <dir>\n"
                  "\n"
                  "Generate deterministic v0.5 synthetic trace self-check fixtures\n"
                  "(trace_schema = 1, provenance = synthetic_selfcheck) for isp-eval:\n"
                  "15 families (rgbir, ae_stats, ae_control, ae_flicker, ae_policy,\n"
                  "awb_stats, awb_control, af_query, af_window, af_search, init_gain,\n"
                  "bypass, iq_load, dummy, day_night) x 3 variants = 45 cases\n"
                  "(synthetic_<token>, synthetic_<token>_sidefx,\n"
                  "synthetic_<token>_nochange). Each case writes manifest.ini and a\n"
                  "22-core-column frames.csv. All fixtures are synthetic self-check\n"
                  "records only: they are not real device records, measure no hardware\n"
                  "and must never be reported as real-device ISP quality evidence.\n"
                  "Per contract, hardware_evidence remains unverified for every\n"
                  "synthetic_selfcheck sample.\n"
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
            (void)printf("isp_eval_synth_trace %s (synthetic trace fixture generator, not an ISP and not hardware evidence)\n",
                         isp_eval_synth_trace_version());
            return 0;
        }
        if (strcmp(arg, "--out") == 0) {
            if (out_dir != NULL) {
                (void)fprintf(stderr, "isp_eval_synth_trace: --out specified more than once\n");
                return 2;
            }
            if (i + 1 >= argc) {
                (void)fprintf(stderr, "isp_eval_synth_trace: --out requires a directory argument\n");
                return 2;
            }
            out_dir = argv[++i];
            if (out_dir[0] == '\0') {
                (void)fprintf(stderr, "isp_eval_synth_trace: --out directory must not be empty\n");
                return 2;
            }
        } else if (strncmp(arg, "--out=", 6) == 0) {
            if (out_dir != NULL) {
                (void)fprintf(stderr, "isp_eval_synth_trace: --out specified more than once\n");
                return 2;
            }
            out_dir = arg + 6;
            if (out_dir[0] == '\0') {
                (void)fprintf(stderr, "isp_eval_synth_trace: --out directory must not be empty\n");
                return 2;
            }
        } else {
            (void)fprintf(stderr, "isp_eval_synth_trace: unknown argument '%s'\n", arg);
            print_usage(stderr);
            return 2;
        }
    }

    if (out_dir == NULL) {
        (void)fprintf(stderr, "isp_eval_synth_trace: missing required --out <dir>\n");
        print_usage(stderr);
        return 2;
    }

    {
        char err[512];
        int rc;

        err[0] = '\0';
        rc = isp_eval_synth_trace_generate(out_dir, err, sizeof(err));
        if (rc != 0) {
            (void)fprintf(stderr, "isp_eval_synth_trace: error: %s\n",
                          err[0] != '\0' ? err : "generation failed");
            return 1;
        }
    }
    (void)printf("isp_eval_synth_trace: wrote %u synthetic_selfcheck trace fixtures to %s "
                 "(not real device records; no hardware measured; hardware_evidence unverified)\n",
                 (unsigned)isp_eval_synth_trace_case_count(), out_dir);
    return 0;
}
