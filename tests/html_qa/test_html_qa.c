#include "qa_html_suite.h"
#include "qa_html_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void usage(void)
{
    (void)printf("Usage: isp_eval_test_html_qa --mode <mode> [options]\n"
                 "  modes: table | cli_contract | image77 | trace45 | offline_move |\n"
                 "         missing_image | inconsistency | chinese_escape | crop_error\n"
                 "  options: --work <dir> --source-root <dir> --cli <path>\n"
                 "           --gen-legacy <path> --gen-detail <path> --gen-optics <path>\n"
                 "           --gen-render <path> --gen-trace <path>\n"
                 "           --cli-present <0|1> --runtime-present <0|1>\n"
                 "           --parser-present <0|1> --image-present <0|1> --report-present <0|1>\n");
}

static int parse_bool(const char *text)
{
    return text != NULL && strcmp(text, "1") == 0;
}

static int set_path(const char *text, char *dst, size_t cap)
{
    char abs[QA_HTML_PATH_MAX];

    if (text == NULL || text[0] == '\0' || strcmp(text, "NONE") == 0) {
        dst[0] = '\0';
        return 0;
    }
    if (qa_make_absolute(text, abs, sizeof(abs)) != 0) {
        if (snprintf(dst, cap, "%s", text) >= (int)cap) {
            return -1;
        }
        return 0;
    }
    if (snprintf(dst, cap, "%s", abs) >= (int)cap) {
        return -1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    qa_paths paths;
    const char *mode = NULL;
    int i;
    int rc;

    memset(&paths, 0, sizeof(paths));
    for (i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        const char *val = NULL;
        if (strcmp(arg, "--help") == 0 || strcmp(arg, "-h") == 0) {
            usage();
            return 0;
        }
        if (i + 1 >= argc) {
            (void)fprintf(stderr, "missing value for %s\n", arg);
            usage();
            return 2;
        }
        val = argv[++i];
        if (strcmp(arg, "--mode") == 0) {
            mode = val;
        } else if (strcmp(arg, "--work") == 0) {
            if (set_path(val, paths.work, sizeof(paths.work)) != 0) {
                (void)fprintf(stderr, "work path too long\n");
                return 2;
            }
        } else if (strcmp(arg, "--source-root") == 0) {
            if (set_path(val, paths.source_root, sizeof(paths.source_root)) != 0) {
                (void)fprintf(stderr, "source root path too long\n");
                return 2;
            }
        } else if (strcmp(arg, "--cli") == 0) {
            if (set_path(val, paths.cli, sizeof(paths.cli)) != 0) {
                (void)fprintf(stderr, "cli path too long\n");
                return 2;
            }
        } else if (strcmp(arg, "--gen-legacy") == 0) {
            if (set_path(val, paths.gen_legacy, sizeof(paths.gen_legacy)) != 0) { return 2; }
        } else if (strcmp(arg, "--gen-detail") == 0) {
            if (set_path(val, paths.gen_detail, sizeof(paths.gen_detail)) != 0) { return 2; }
        } else if (strcmp(arg, "--gen-optics") == 0) {
            if (set_path(val, paths.gen_optics, sizeof(paths.gen_optics)) != 0) { return 2; }
        } else if (strcmp(arg, "--gen-render") == 0) {
            if (set_path(val, paths.gen_render, sizeof(paths.gen_render)) != 0) { return 2; }
        } else if (strcmp(arg, "--gen-trace") == 0) {
            if (set_path(val, paths.gen_trace, sizeof(paths.gen_trace)) != 0) { return 2; }
        } else if (strcmp(arg, "--cli-present") == 0) {
            paths.cli_present = parse_bool(val);
        } else if (strcmp(arg, "--runtime-present") == 0) {
            paths.runtime_present = parse_bool(val);
        } else if (strcmp(arg, "--parser-present") == 0) {
            paths.parser_present = parse_bool(val);
        } else if (strcmp(arg, "--image-present") == 0) {
            paths.image_present = parse_bool(val);
        } else if (strcmp(arg, "--report-present") == 0) {
            paths.report_present = parse_bool(val);
        } else {
            (void)fprintf(stderr, "unknown option: %s\n", arg);
            usage();
            return 2;
        }
    }
    if (mode == NULL || mode[0] == '\0') {
        (void)fprintf(stderr, "--mode is required\n");
        usage();
        return 2;
    }
    if (strcmp(mode, "table") != 0 && paths.work[0] == '\0') {
        (void)fprintf(stderr, "--work is required\n");
        usage();
        return 2;
    }
    rc = qa_run_mode(mode, &paths);
    if (rc == 2) {
        (void)fprintf(stderr, "unknown mode: %s\n", mode);
        usage();
    }
    return rc;
}
