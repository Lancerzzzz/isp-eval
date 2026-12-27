#include "cli_args.h"

#include "isp_eval/types.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifndef ISP_EVAL_CLI_GIT_COMMIT
#define ISP_EVAL_CLI_GIT_COMMIT "unknown"
#endif

static int usage_error(char *errbuf, size_t errbuf_size, const char *format, ...)
{
    va_list args;

    if (errbuf != NULL && errbuf_size > 0) {
        va_start(args, format);
        (void)vsnprintf(errbuf, errbuf_size, format, args);
        va_end(args);
        errbuf[errbuf_size - 1] = '\0';
    }
    return ISP_EVAL_CLI_EXIT_USAGE;
}

static bool parse_u32_decimal(const char *text, uint32_t *out_value)
{
    uint32_t value = 0;
    size_t i;

    if (text == NULL || text[0] == '\0' || out_value == NULL) {
        return false;
    }
    for (i = 0; text[i] != '\0'; ++i) {
        unsigned digit;

        if (text[i] < '0' || text[i] > '9') {
            return false;
        }
        digit = (unsigned)(text[i] - '0');
        if (value > (UINT32_MAX - digit) / 10u) {
            return false;
        }
        value = value * 10u + digit;
    }
    *out_value = value;
    return true;
}

static bool match_option(const char *arg, const char *name, const char **inline_value)
{
    size_t name_len = strlen(name);

    *inline_value = NULL;
    if (strcmp(arg, name) == 0) {
        return true;
    }
    if (strncmp(arg, name, name_len) == 0 && arg[name_len] == '=') {
        *inline_value = arg + name_len + 1;
        return true;
    }
    return false;
}

int isp_eval_cli_parse_args(int argc, char *const argv[], isp_eval_cli_options *opts, char *errbuf,
                            size_t errbuf_size)
{
    int i;
    bool seen_manifest = false;
    bool seen_out = false;
    bool seen_crop = false;
    isp_eval_cli_command command;

    if (errbuf != NULL && errbuf_size > 0) {
        errbuf[0] = '\0';
    }
    if (opts == NULL) {
        return usage_error(errbuf, errbuf_size, "internal error: options is null");
    }
    memset(opts, 0, sizeof(*opts));
    if (argc < 1 || argv == NULL) {
        return usage_error(errbuf, errbuf_size, "missing command");
    }
    if (argc == 1) {
        return usage_error(errbuf, errbuf_size,
                           "missing command (expected 'run', 'trace', 'report', '--version' or '--help')");
    }

    if (strcmp(argv[1], "--version") == 0 || strcmp(argv[1], "-V") == 0) {
        if (argc != 2) {
            return usage_error(errbuf, errbuf_size, "option '%s' does not take extra arguments", argv[1]);
        }
        opts->command = ISP_EVAL_CLI_CMD_VERSION;
        return 0;
    }
    if (strcmp(argv[1], "--help") == 0 || strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "help") == 0) {
        if (argc != 2) {
            return usage_error(errbuf, errbuf_size, "option '%s' does not take extra arguments", argv[1]);
        }
        opts->command = ISP_EVAL_CLI_CMD_HELP;
        return 0;
    }
    if (strcmp(argv[1], "run") == 0) {
        command = ISP_EVAL_CLI_CMD_RUN;
    } else if (strcmp(argv[1], "trace") == 0) {
        command = ISP_EVAL_CLI_CMD_TRACE;
    } else if (strcmp(argv[1], "report") == 0) {
        command = ISP_EVAL_CLI_CMD_REPORT;
    } else {
        return usage_error(errbuf, errbuf_size, "unknown command '%s'", argv[1]);
    }

    for (i = 2; i < argc; ++i) {
        const char *arg = argv[i];
        const char *inline_value = NULL;
        const char *value = NULL;

        if (command != ISP_EVAL_CLI_CMD_REPORT && match_option(arg, "--manifest", &inline_value)) {
            if (seen_manifest) {
                return usage_error(errbuf, errbuf_size, "option '--manifest' specified more than once");
            }
            if (inline_value != NULL) {
                value = inline_value;
            } else {
                if (i + 1 >= argc) {
                    return usage_error(errbuf, errbuf_size, "option '--manifest' requires a value");
                }
                value = argv[++i];
            }
            if (value[0] == '\0') {
                return usage_error(errbuf, errbuf_size, "option '--manifest' requires a non-empty value");
            }
            opts->manifest_path = value;
            seen_manifest = true;
            continue;
        }

        if (match_option(arg, "--out", &inline_value)) {
            if (seen_out) {
                return usage_error(errbuf, errbuf_size, "option '--out' specified more than once");
            }
            if (inline_value != NULL) {
                value = inline_value;
            } else {
                if (i + 1 >= argc) {
                    return usage_error(errbuf, errbuf_size, "option '--out' requires a value");
                }
                value = argv[++i];
            }
            if (value[0] == '\0') {
                return usage_error(errbuf, errbuf_size, "option '--out' requires a non-empty value");
            }
            opts->output_dir = value;
            seen_out = true;
            continue;
        }

        if (command == ISP_EVAL_CLI_CMD_REPORT && match_option(arg, "--input", &inline_value)) {
            if (opts->input_dir != NULL) {
                return usage_error(errbuf, errbuf_size, "option '--input' specified more than once");
            }
            if (inline_value != NULL) {
                value = inline_value;
            } else {
                if (i + 1 >= argc) {
                    return usage_error(errbuf, errbuf_size, "option '--input' requires a value");
                }
                value = argv[++i];
            }
            if (value[0] == '\0') {
                return usage_error(errbuf, errbuf_size, "option '--input' requires a non-empty value");
            }
            opts->input_dir = value;
            continue;
        }

        if (command == ISP_EVAL_CLI_CMD_RUN && match_option(arg, "--crop-frame", &inline_value)) {
            uint32_t offset = 0;

            if (seen_crop) {
                return usage_error(errbuf, errbuf_size, "option '--crop-frame' specified more than once");
            }
            if (inline_value != NULL) {
                value = inline_value;
            } else {
                if (i + 1 >= argc) {
                    return usage_error(errbuf, errbuf_size, "option '--crop-frame' requires a value");
                }
                value = argv[++i];
            }
            if (!parse_u32_decimal(value, &offset)) {
                return usage_error(errbuf, errbuf_size,
                                   "invalid --crop-frame value '%s' (expected unsigned 32-bit decimal integer)",
                                   value);
            }
            opts->crop_frame_offset = offset;
            opts->crop_frame_given = true;
            seen_crop = true;
            continue;
        }

        if (arg[0] == '-') {
            return usage_error(errbuf, errbuf_size, "unknown option '%s'", arg);
        }
        return usage_error(errbuf, errbuf_size, "unexpected argument '%s'", arg);
    }

    if (command == ISP_EVAL_CLI_CMD_REPORT) {
        if (opts->input_dir == NULL) {
            return usage_error(errbuf, errbuf_size, "missing required option '--input'");
        }
    } else if (!seen_manifest) {
        return usage_error(errbuf, errbuf_size, "missing required option '--manifest'");
    }
    if (!seen_out) {
        return usage_error(errbuf, errbuf_size, "missing required option '--out'");
    }
    opts->command = command;
    return 0;
}

void isp_eval_cli_usage(FILE *stream, const char *prog)
{
    const char *name;

    if (stream == NULL) {
        return;
    }
    name = (prog != NULL && prog[0] != '\0') ? prog : "isp_eval";
    (void)fprintf(stream,
                  "Usage:\n"
                  "  %s run --manifest <path> --out <dir> [--crop-frame <offset>]\n"
                  "  %s trace --manifest <path> --out <dir>\n"
                  "  %s report --input <dir> --out <html-file>\n"
                  "  %s --version\n"
                  "  %s --help\n"
                  "\n"
                  "Options:\n"
                  "  --manifest <path>      schema-1 manifest (.ini) for run, or trace v1 manifest for trace\n"
                  "  --input <dir>          existing report directory (summary.txt + metrics.csv + crops) for report\n"
                  "  --out <path>           output directory (run/trace) or new HTML file (report)\n"
                  "  --crop-frame <offset>  0-based frame offset within compared frames (default 0)\n"
                  "  --version              print version and contract version\n"
                  "  --help                 print this help\n"
                  "\n"
                  "P0 examples are generated separately; only modes linked into this build can run.\n"
                  "The legacy chroma_nr and the optional chroma_nr_multiframe are distinct modes.\n"
                  "\n"
                  "Exit codes:\n"
                  "  0  report/HTML written (any verdict)\n"
                  "  2  usage error\n"
                  "  3  manifest/file/source/report/input error or missing dependency\n"
                  "  4  evaluator hard error\n",
                  name, name, name, name, name);
}

void isp_eval_cli_evaluator_version(char *out, size_t out_size)
{
    const char *commit = ISP_EVAL_CLI_GIT_COMMIT;

    if (out == NULL || out_size == 0) {
        return;
    }
    if (commit != NULL && commit[0] != '\0' && strcmp(commit, "unknown") != 0) {
        (void)snprintf(out, out_size, "isp-eval %s+git.%s", ISP_EVAL_VERSION_STRING, commit);
    } else {
        (void)snprintf(out, out_size, "isp-eval %s", ISP_EVAL_VERSION_STRING);
    }
    out[out_size - 1] = '\0';
}
