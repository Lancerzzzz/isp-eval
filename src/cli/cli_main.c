#include "cli_args.h"

#include "isp_eval/isp_eval.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifndef ISP_EVAL_CLI_HAVE_IO
#define ISP_EVAL_CLI_HAVE_IO 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_3DNR
#define ISP_EVAL_CLI_HAVE_3DNR 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_HDRWDR
#define ISP_EVAL_CLI_HAVE_HDRWDR 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_ALSC
#define ISP_EVAL_CLI_HAVE_ALSC 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_CCM
#define ISP_EVAL_CLI_HAVE_CCM 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_DEMOSAIC
#define ISP_EVAL_CLI_HAVE_DEMOSAIC 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_REPORT
#define ISP_EVAL_CLI_HAVE_REPORT 0
#endif

static void print_error(const char *message)
{
    (void)fprintf(stderr, "isp_eval: error: %s\n", (message != NULL) ? message : "unknown error");
}

#if ISP_EVAL_CLI_HAVE_IO && ISP_EVAL_CLI_HAVE_REPORT
static void print_isp_error(const char *what, const char *detail, const isp_eval_error *err, isp_eval_status status)
{
    const char *message = (err != NULL && err->message[0] != '\0') ? err->message : isp_eval_status_name(status);

    if (detail != NULL && detail[0] != '\0') {
        (void)fprintf(stderr, "isp_eval: error: %s '%s': %s\n", what, detail, message);
    } else {
        (void)fprintf(stderr, "isp_eval: error: %s: %s\n", what, message);
    }
}

static bool module_available(isp_eval_module module)
{
    switch (module) {
    case ISP_EVAL_MODULE_3DNR:
        return ISP_EVAL_CLI_HAVE_3DNR != 0;
    case ISP_EVAL_MODULE_HDR:
    case ISP_EVAL_MODULE_WDR:
        return ISP_EVAL_CLI_HAVE_HDRWDR != 0;
    case ISP_EVAL_MODULE_ALSC:
        return ISP_EVAL_CLI_HAVE_ALSC != 0;
    case ISP_EVAL_MODULE_CCM:
        return ISP_EVAL_CLI_HAVE_CCM != 0;
    case ISP_EVAL_MODULE_DEMOSAIC:
        return ISP_EVAL_CLI_HAVE_DEMOSAIC != 0;
    case ISP_EVAL_MODULE_UNKNOWN:
    default:
        return false;
    }
}

static int dispatch_module(const isp_eval_eval_input *input, isp_eval_module_result *result, isp_eval_error *err)
{
    isp_eval_status status = ISP_EVAL_ERR_UNSUPPORTED;
    char message[ISP_EVAL_REASON_MAX];

    isp_eval_error_clear(err);
    switch (input->manifest->module) {
    case ISP_EVAL_MODULE_3DNR:
#if ISP_EVAL_CLI_HAVE_3DNR
        status = isp_eval_eval_3dnr(input, result, err);
#else
        (void)isp_eval_error_set(err, ISP_EVAL_ERR_UNSUPPORTED,
                                 "module '3dnr' is not available in this build (missing isp_eval_3dnr)");
#endif
        break;
    case ISP_EVAL_MODULE_HDR:
#if ISP_EVAL_CLI_HAVE_HDRWDR
        status = isp_eval_eval_hdr(input, result, err);
#else
        (void)isp_eval_error_set(err, ISP_EVAL_ERR_UNSUPPORTED,
                                 "module 'hdr' is not available in this build (missing isp_eval_hdrwdr)");
#endif
        break;
    case ISP_EVAL_MODULE_WDR:
#if ISP_EVAL_CLI_HAVE_HDRWDR
        status = isp_eval_eval_wdr(input, result, err);
#else
        (void)isp_eval_error_set(err, ISP_EVAL_ERR_UNSUPPORTED,
                                 "module 'wdr' is not available in this build (missing isp_eval_hdrwdr)");
#endif
        break;
    case ISP_EVAL_MODULE_ALSC:
#if ISP_EVAL_CLI_HAVE_ALSC
        status = isp_eval_eval_alsc(input, result, err);
#else
        (void)isp_eval_error_set(err, ISP_EVAL_ERR_UNSUPPORTED,
                                 "module 'alsc' is not available in this build (missing isp_eval_alsc)");
#endif
        break;
    case ISP_EVAL_MODULE_CCM:
#if ISP_EVAL_CLI_HAVE_CCM
        status = isp_eval_eval_ccm(input, result, err);
#else
        (void)isp_eval_error_set(err, ISP_EVAL_ERR_UNSUPPORTED,
                                 "module 'ccm' is not available in this build (missing isp_eval_ccm)");
#endif
        break;
    case ISP_EVAL_MODULE_DEMOSAIC:
#if ISP_EVAL_CLI_HAVE_DEMOSAIC
        status = isp_eval_eval_demosaic(input, result, err);
#else
        (void)isp_eval_error_set(err, ISP_EVAL_ERR_UNSUPPORTED,
                                 "module 'demosaic' is not available in this build (missing isp_eval_demosaic)");
#endif
        break;
    case ISP_EVAL_MODULE_UNKNOWN:
    default:
        (void)isp_eval_error_set(err, ISP_EVAL_ERR_UNSUPPORTED, "unknown module in manifest");
        break;
    }

    if (status == ISP_EVAL_OK) {
        return ISP_EVAL_CLI_EXIT_OK;
    }
    if (status == ISP_EVAL_ERR_UNSUPPORTED) {
        if (err != NULL && err->message[0] != '\0') {
            print_error(err->message);
        } else {
            (void)snprintf(message, sizeof(message), "unsupported module '%s'",
                           isp_eval_module_name(input->manifest->module));
            message[sizeof(message) - 1] = '\0';
            print_error(message);
        }
        return ISP_EVAL_CLI_EXIT_INPUT;
    }
    print_isp_error("evaluator", isp_eval_module_name(input->manifest->module), err, status);
    return ISP_EVAL_CLI_EXIT_EVALUATOR;
}

static void close_sources(isp_eval_source **arm_a, isp_eval_source **arm_b, isp_eval_source *refs[ISP_EVAL_REF_KIND_COUNT])
{
    size_t kind;

    for (kind = 0; kind < (size_t)ISP_EVAL_REF_KIND_COUNT; ++kind) {
        if (refs[kind] != NULL) {
            isp_eval_source_close(refs[kind]);
            refs[kind] = NULL;
        }
    }
    if (*arm_b != NULL) {
        isp_eval_source_close(*arm_b);
        *arm_b = NULL;
    }
    if (*arm_a != NULL) {
        isp_eval_source_close(*arm_a);
        *arm_a = NULL;
    }
}
#endif

static int cli_run(const isp_eval_cli_options *opts)
{
#if !ISP_EVAL_CLI_HAVE_IO
    (void)opts;
    print_error("unsupported build: isp_eval_io (manifest/file source) is not available; no report was written");
    return ISP_EVAL_CLI_EXIT_INPUT;
#elif !ISP_EVAL_CLI_HAVE_REPORT
    (void)opts;
    print_error("unsupported build: isp_eval_report (report writer) is not available; no report was written");
    return ISP_EVAL_CLI_EXIT_INPUT;
#else
    isp_eval_manifest manifest;
    isp_eval_eval_input input;
    isp_eval_module_result result;
    isp_eval_report_options report_options;
    isp_eval_error err;
    isp_eval_status status;
    isp_eval_source *arm_a = NULL;
    isp_eval_source *arm_b = NULL;
    isp_eval_source *refs[ISP_EVAL_REF_KIND_COUNT];
    size_t kind;
    int exit_code;
    char version[160];
    char message[ISP_EVAL_REASON_MAX];

    memset(&manifest, 0, sizeof(manifest));
    memset(&input, 0, sizeof(input));
    memset(&result, 0, sizeof(result));
    for (kind = 0; kind < (size_t)ISP_EVAL_REF_KIND_COUNT; ++kind) {
        refs[kind] = NULL;
    }

    isp_eval_error_clear(&err);
    status = isp_eval_manifest_load_file(opts->manifest_path, &manifest, &err);
    if (status != ISP_EVAL_OK) {
        print_isp_error("manifest", opts->manifest_path, &err, status);
        return ISP_EVAL_CLI_EXIT_INPUT;
    }

    if (!module_available(manifest.module)) {
        (void)snprintf(message, sizeof(message),
                       "module '%s' is not available in this build (missing module library); no report was written",
                       isp_eval_module_name(manifest.module));
        message[sizeof(message) - 1] = '\0';
        print_error(message);
        return ISP_EVAL_CLI_EXIT_INPUT;
    }

    isp_eval_error_clear(&err);
    status = isp_eval_file_source_open(&manifest.arm_a, &arm_a, &err);
    if (status != ISP_EVAL_OK) {
        print_isp_error("open arm_a", manifest.arm_a.path, &err, status);
        close_sources(&arm_a, &arm_b, refs);
        return ISP_EVAL_CLI_EXIT_INPUT;
    }
    isp_eval_error_clear(&err);
    status = isp_eval_file_source_open(&manifest.arm_b, &arm_b, &err);
    if (status != ISP_EVAL_OK) {
        print_isp_error("open arm_b", manifest.arm_b.path, &err, status);
        close_sources(&arm_a, &arm_b, refs);
        return ISP_EVAL_CLI_EXIT_INPUT;
    }

    for (kind = 0; kind < (size_t)ISP_EVAL_REF_KIND_COUNT; ++kind) {
        const isp_eval_ref_spec *ref = &manifest.refs[kind];
        char detail[ISP_EVAL_NAME_MAX + 32];

        if (!ref->present || !ref->valid) {
            continue;
        }
        isp_eval_error_clear(&err);
        status = isp_eval_file_source_open(&ref->source, &refs[kind], &err);
        if (status != ISP_EVAL_OK) {
            (void)snprintf(detail, sizeof(detail), "ref.%s", isp_eval_ref_kind_name((isp_eval_ref_kind)kind));
            detail[sizeof(detail) - 1] = '\0';
            print_isp_error("open reference", detail, &err, status);
            close_sources(&arm_a, &arm_b, refs);
            return ISP_EVAL_CLI_EXIT_INPUT;
        }
    }

    input.manifest = &manifest;
    input.arm_a = arm_a;
    input.arm_b = arm_b;
    for (kind = 0; kind < (size_t)ISP_EVAL_REF_KIND_COUNT; ++kind) {
        input.refs[kind] = refs[kind];
    }

    isp_eval_module_result_init(&result, manifest.module);
    exit_code = dispatch_module(&input, &result, &err);
    if (exit_code != ISP_EVAL_CLI_EXIT_OK) {
        close_sources(&arm_a, &arm_b, refs);
        return exit_code;
    }

    report_options.output_dir = opts->output_dir;
    report_options.crop_frame_offset = opts->crop_frame_offset;
    isp_eval_cli_evaluator_version(version, sizeof(version));
    isp_eval_error_clear(&err);
    status = isp_eval_report_write(&manifest, &result, &report_options, version, &err);
    if (status != ISP_EVAL_OK) {
        print_isp_error("write report", opts->output_dir, &err, status);
        close_sources(&arm_a, &arm_b, refs);
        return ISP_EVAL_CLI_EXIT_INPUT;
    }

    close_sources(&arm_a, &arm_b, refs);
    return ISP_EVAL_CLI_EXIT_OK;
#endif
}

int main(int argc, char *argv[])
{
    isp_eval_cli_options opts;
    char errbuf[256];
    int parse_result;
    const char *prog = (argc > 0 && argv[0] != NULL && argv[0][0] != '\0') ? argv[0] : "isp_eval";

    parse_result = isp_eval_cli_parse_args(argc, (char *const *)argv, &opts, errbuf, sizeof(errbuf));
    if (parse_result != ISP_EVAL_CLI_EXIT_OK) {
        if (errbuf[0] != '\0') {
            (void)fprintf(stderr, "isp_eval: error: %s\n", errbuf);
        }
        (void)fprintf(stderr, "\n");
        isp_eval_cli_usage(stderr, prog);
        return parse_result;
    }

    switch (opts.command) {
    case ISP_EVAL_CLI_CMD_HELP:
        isp_eval_cli_usage(stdout, prog);
        return ISP_EVAL_CLI_EXIT_OK;
    case ISP_EVAL_CLI_CMD_VERSION: {
        char version[160];
        isp_eval_cli_evaluator_version(version, sizeof(version));
        (void)printf("%s (contract %d)\n", version, ISP_EVAL_CONTRACT_VERSION);
        return ISP_EVAL_CLI_EXIT_OK;
    }
    case ISP_EVAL_CLI_CMD_RUN:
        return cli_run(&opts);
    default:
        print_error("internal error: unknown command");
        return ISP_EVAL_CLI_EXIT_USAGE;
    }
}
