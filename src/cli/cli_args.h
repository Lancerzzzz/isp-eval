#ifndef ISP_EVAL_CLI_ARGS_H
#define ISP_EVAL_CLI_ARGS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

/* Frozen CLI exit codes (docs/contract.md section 8.1). */
#define ISP_EVAL_CLI_EXIT_OK 0
#define ISP_EVAL_CLI_EXIT_USAGE 2
#define ISP_EVAL_CLI_EXIT_INPUT 3
#define ISP_EVAL_CLI_EXIT_EVALUATOR 4

typedef enum isp_eval_cli_command {
    ISP_EVAL_CLI_CMD_RUN = 1,
    ISP_EVAL_CLI_CMD_VERSION = 2,
    ISP_EVAL_CLI_CMD_HELP = 3,
    ISP_EVAL_CLI_CMD_TRACE = 4,
    ISP_EVAL_CLI_CMD_REPORT = 5
} isp_eval_cli_command;

typedef struct isp_eval_cli_options {
    isp_eval_cli_command command;
    const char *manifest_path;
    const char *input_dir;    /* existing report directory for `report` */
    const char *output_dir;
    uint32_t crop_frame_offset;
    bool crop_frame_given;
} isp_eval_cli_options;

/*
 * Pure C11 argument parser. Never prints or exits.
 * Returns 0 on success, ISP_EVAL_CLI_EXIT_USAGE (2) on usage error; in the
 * latter case a NUL-terminated message is written to errbuf (if non-NULL,
 * errbuf_size > 0).
 *
 * Accepted forms:
 *   isp_eval --version | -V
 *   isp_eval --help | -h | help
 *   isp_eval run --manifest <path> --out <dir> [--crop-frame <offset>]
 *   isp_eval run --manifest=<path> --out=<dir> [--crop-frame=<offset>]
 *   isp_eval trace --manifest <path> --out <dir>
 *   isp_eval trace --manifest=<path> --out=<dir>
 *   isp_eval report --input <dir> --out <html-file>
 *   isp_eval report --input=<dir> --out=<html-file>
 *
 * Options may appear in any order; duplicates, unknown arguments, missing or
 * empty values and invalid/overflowing u32 crop offsets are usage errors.
 */
int isp_eval_cli_parse_args(int argc, char *const argv[], isp_eval_cli_options *opts, char *errbuf,
                            size_t errbuf_size);

/* Print usage/exit-code help to stream (uses "isp_eval" if prog is NULL/empty). */
void isp_eval_cli_usage(FILE *stream, const char *prog);

/*
 * Build the evaluator_version string recorded in reports:
 * "isp-eval 0.7.0+git.<commit>" when a commit was injected at configure time,
 * otherwise "isp-eval 0.7.0".
 */
void isp_eval_cli_evaluator_version(char *out, size_t out_size);

#endif /* ISP_EVAL_CLI_ARGS_H */
