#include "cli_args.h"

#include "isp_eval/html_report.h"
#include "isp_eval/isp_eval.h"
#include "isp_eval/trace.h"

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
#ifndef ISP_EVAL_CLI_HAVE_LUMA_NR
#define ISP_EVAL_CLI_HAVE_LUMA_NR 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_CHROMA_NR
#define ISP_EVAL_CLI_HAVE_CHROMA_NR 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_SHARPNESS
#define ISP_EVAL_CLI_HAVE_SHARPNESS 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_DPC
#define ISP_EVAL_CLI_HAVE_DPC 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_DESPIKE
#define ISP_EVAL_CLI_HAVE_DESPIKE 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_OBC
#define ISP_EVAL_CLI_HAVE_OBC 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_LSC
#define ISP_EVAL_CLI_HAVE_LSC 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_CROSSTALK
#define ISP_EVAL_CLI_HAVE_CROSSTALK 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_FALSE_COLOR
#define ISP_EVAL_CLI_HAVE_FALSE_COLOR 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_PFC
#define ISP_EVAL_CLI_HAVE_PFC 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_COLOR_TO_GRAY
#define ISP_EVAL_CLI_HAVE_COLOR_TO_GRAY 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_HSV
#define ISP_EVAL_CLI_HAVE_HSV 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_SATURATION
#define ISP_EVAL_CLI_HAVE_SATURATION 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_CONTRAST_BRIGHTNESS
#define ISP_EVAL_CLI_HAVE_CONTRAST_BRIGHTNESS 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_GAMMA
#define ISP_EVAL_CLI_HAVE_GAMMA 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_ADAPTIVE_GAMMA
#define ISP_EVAL_CLI_HAVE_ADAPTIVE_GAMMA 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_COLOR_TRANSFORM
#define ISP_EVAL_CLI_HAVE_COLOR_TRANSFORM 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_DEHAZE
#define ISP_EVAL_CLI_HAVE_DEHAZE 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_TEMPERATURE_COMPENSATION
#define ISP_EVAL_CLI_HAVE_TEMPERATURE_COMPENSATION 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_FALSE_COLOR_CHART
#define ISP_EVAL_CLI_HAVE_FALSE_COLOR_CHART 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_LUMA_NR_MULTIFRAME
#define ISP_EVAL_CLI_HAVE_LUMA_NR_MULTIFRAME 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_CHROMA_NR_MULTIFRAME
#define ISP_EVAL_CLI_HAVE_CHROMA_NR_MULTIFRAME 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_REPORT
#define ISP_EVAL_CLI_HAVE_REPORT 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_TRACE_IO
#define ISP_EVAL_CLI_HAVE_TRACE_IO 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_HTML_REPORT
#define ISP_EVAL_CLI_HAVE_HTML_REPORT 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_HTML_PARSE
#define ISP_EVAL_CLI_HAVE_HTML_PARSE 0
#endif
#ifndef ISP_EVAL_CLI_HAVE_HTML_IMAGE
#define ISP_EVAL_CLI_HAVE_HTML_IMAGE 0
#endif

static void print_error(const char *message)
{
    (void)fprintf(stderr, "isp_eval: error: %s\n", (message != NULL) ? message : "unknown error");
}

#if ISP_EVAL_CLI_HAVE_IO && ISP_EVAL_CLI_HAVE_REPORT
/*
 * Maintainable CLI module table. Adding a module means adding one row here
 * (plus its public enum/prototype and CMake target); availability is wired
 * from the optional static-library targets via ISP_EVAL_MODULE_STREAMS
 * in the top-level CMakeLists.txt. Unavailable modules keep a NULL function
 * pointer and report an explicit unsupported error instead of faking a pass.
 */
#define ISP_EVAL_CLI_CAT2(a, b) a##b
#define ISP_EVAL_CLI_CAT(a, b) ISP_EVAL_CLI_CAT2(a, b)
#define ISP_EVAL_CLI_HAVE_VALUE(tag) ISP_EVAL_CLI_CAT(ISP_EVAL_CLI_HAVE_##tag, )
#define ISP_EVAL_CLI_FN_LOOKUP(fn_tag, have_tag)                                                      \
    ISP_EVAL_CLI_CAT(ISP_EVAL_CLI_CAT(ISP_EVAL_CLI_FN_##fn_tag, _), ISP_EVAL_CLI_HAVE_VALUE(have_tag))

#define ISP_EVAL_CLI_FN_3DNR_0 NULL
#define ISP_EVAL_CLI_FN_3DNR_1 isp_eval_eval_3dnr
#define ISP_EVAL_CLI_FN_HDR_0 NULL
#define ISP_EVAL_CLI_FN_HDR_1 isp_eval_eval_hdr
#define ISP_EVAL_CLI_FN_WDR_0 NULL
#define ISP_EVAL_CLI_FN_WDR_1 isp_eval_eval_wdr
#define ISP_EVAL_CLI_FN_ALSC_0 NULL
#define ISP_EVAL_CLI_FN_ALSC_1 isp_eval_eval_alsc
#define ISP_EVAL_CLI_FN_CCM_0 NULL
#define ISP_EVAL_CLI_FN_CCM_1 isp_eval_eval_ccm
#define ISP_EVAL_CLI_FN_DEMOSAIC_0 NULL
#define ISP_EVAL_CLI_FN_DEMOSAIC_1 isp_eval_eval_demosaic
#define ISP_EVAL_CLI_FN_LUMA_NR_0 NULL
#define ISP_EVAL_CLI_FN_LUMA_NR_1 isp_eval_eval_luma_nr
#define ISP_EVAL_CLI_FN_CHROMA_NR_0 NULL
#define ISP_EVAL_CLI_FN_CHROMA_NR_1 isp_eval_eval_chroma_nr
#define ISP_EVAL_CLI_FN_SHARPNESS_0 NULL
#define ISP_EVAL_CLI_FN_SHARPNESS_1 isp_eval_eval_sharpness
#define ISP_EVAL_CLI_FN_DPC_0 NULL
#define ISP_EVAL_CLI_FN_DPC_1 isp_eval_eval_dpc
#define ISP_EVAL_CLI_FN_DESPIKE_0 NULL
#define ISP_EVAL_CLI_FN_DESPIKE_1 isp_eval_eval_despike
#define ISP_EVAL_CLI_FN_OBC_0 NULL
#define ISP_EVAL_CLI_FN_OBC_1 isp_eval_eval_obc
#define ISP_EVAL_CLI_FN_LSC_0 NULL
#define ISP_EVAL_CLI_FN_LSC_1 isp_eval_eval_lsc
#define ISP_EVAL_CLI_FN_CROSSTALK_0 NULL
#define ISP_EVAL_CLI_FN_CROSSTALK_1 isp_eval_eval_crosstalk
#define ISP_EVAL_CLI_FN_FALSE_COLOR_0 NULL
#define ISP_EVAL_CLI_FN_FALSE_COLOR_1 isp_eval_eval_false_color
#define ISP_EVAL_CLI_FN_PFC_0 NULL
#define ISP_EVAL_CLI_FN_PFC_1 isp_eval_eval_pfc
#define ISP_EVAL_CLI_FN_COLOR_TO_GRAY_0 NULL
#define ISP_EVAL_CLI_FN_COLOR_TO_GRAY_1 isp_eval_eval_color_to_gray
#define ISP_EVAL_CLI_FN_HSV_0 NULL
#define ISP_EVAL_CLI_FN_HSV_1 isp_eval_eval_hsv
#define ISP_EVAL_CLI_FN_SATURATION_0 NULL
#define ISP_EVAL_CLI_FN_SATURATION_1 isp_eval_eval_saturation
#define ISP_EVAL_CLI_FN_CONTRAST_BRIGHTNESS_0 NULL
#define ISP_EVAL_CLI_FN_CONTRAST_BRIGHTNESS_1 isp_eval_eval_contrast_brightness
#define ISP_EVAL_CLI_FN_GAMMA_0 NULL
#define ISP_EVAL_CLI_FN_GAMMA_1 isp_eval_eval_gamma
#define ISP_EVAL_CLI_FN_ADAPTIVE_GAMMA_0 NULL
#define ISP_EVAL_CLI_FN_ADAPTIVE_GAMMA_1 isp_eval_eval_adaptive_gamma
#define ISP_EVAL_CLI_FN_COLOR_TRANSFORM_0 NULL
#define ISP_EVAL_CLI_FN_COLOR_TRANSFORM_1 isp_eval_eval_color_transform
#define ISP_EVAL_CLI_FN_DEHAZE_0 NULL
#define ISP_EVAL_CLI_FN_DEHAZE_1 isp_eval_eval_dehaze
#define ISP_EVAL_CLI_FN_TEMPERATURE_COMPENSATION_0 NULL
#define ISP_EVAL_CLI_FN_TEMPERATURE_COMPENSATION_1 isp_eval_eval_temperature_compensation
#define ISP_EVAL_CLI_FN_FALSE_COLOR_CHART_0 NULL
#define ISP_EVAL_CLI_FN_FALSE_COLOR_CHART_1 isp_eval_eval_false_color_chart
#define ISP_EVAL_CLI_FN_LUMA_NR_MULTIFRAME_0 NULL
#define ISP_EVAL_CLI_FN_LUMA_NR_MULTIFRAME_1 isp_eval_eval_luma_nr_multiframe
#define ISP_EVAL_CLI_FN_CHROMA_NR_MULTIFRAME_0 NULL
#define ISP_EVAL_CLI_FN_CHROMA_NR_MULTIFRAME_1 isp_eval_eval_chroma_nr_multiframe

typedef isp_eval_status (*isp_eval_cli_eval_fn)(const isp_eval_eval_input *, isp_eval_module_result *,
                                                isp_eval_error *);

typedef struct cli_module_entry {
    isp_eval_module module;
    isp_eval_cli_eval_fn evaluate;
    bool available;
    const char *library;
} cli_module_entry;

#define ISP_EVAL_CLI_MODULE_TABLE(X)                                                                  \
    X(ISP_EVAL_MODULE_3DNR, 3DNR, 3DNR, "isp_eval_3dnr")                                              \
    X(ISP_EVAL_MODULE_HDR, HDR, HDRWDR, "isp_eval_hdrwdr")                                            \
    X(ISP_EVAL_MODULE_WDR, WDR, HDRWDR, "isp_eval_hdrwdr")                                            \
    X(ISP_EVAL_MODULE_ALSC, ALSC, ALSC, "isp_eval_alsc")                                              \
    X(ISP_EVAL_MODULE_CCM, CCM, CCM, "isp_eval_ccm")                                                  \
    X(ISP_EVAL_MODULE_DEMOSAIC, DEMOSAIC, DEMOSAIC, "isp_eval_demosaic")                              \
    X(ISP_EVAL_MODULE_LUMA_NR, LUMA_NR, LUMA_NR, "isp_eval_luma_nr")                                  \
    X(ISP_EVAL_MODULE_CHROMA_NR, CHROMA_NR, CHROMA_NR, "isp_eval_chroma_nr")                          \
    X(ISP_EVAL_MODULE_SHARPNESS, SHARPNESS, SHARPNESS, "isp_eval_sharpness")                          \
    X(ISP_EVAL_MODULE_DPC, DPC, DPC, "isp_eval_dpc")                                                  \
    X(ISP_EVAL_MODULE_DESPIKE, DESPIKE, DESPIKE, "isp_eval_despike")                                  \
    X(ISP_EVAL_MODULE_OBC, OBC, OBC, "isp_eval_obc")                                                  \
    X(ISP_EVAL_MODULE_LSC, LSC, LSC, "isp_eval_lsc")                                                  \
    X(ISP_EVAL_MODULE_CROSSTALK, CROSSTALK, CROSSTALK, "isp_eval_crosstalk")                          \
    X(ISP_EVAL_MODULE_FALSE_COLOR, FALSE_COLOR, FALSE_COLOR, "isp_eval_false_color")                  \
    X(ISP_EVAL_MODULE_PFC, PFC, PFC, "isp_eval_pfc")                                                  \
    X(ISP_EVAL_MODULE_COLOR_TO_GRAY, COLOR_TO_GRAY, COLOR_TO_GRAY, "isp_eval_color_to_gray")          \
    X(ISP_EVAL_MODULE_HSV, HSV, HSV, "isp_eval_hsv")                                                  \
    X(ISP_EVAL_MODULE_SATURATION, SATURATION, SATURATION, "isp_eval_saturation")                      \
    X(ISP_EVAL_MODULE_CONTRAST_BRIGHTNESS, CONTRAST_BRIGHTNESS, CONTRAST_BRIGHTNESS,                  \
      "isp_eval_contrast_brightness")                                                                 \
    X(ISP_EVAL_MODULE_GAMMA, GAMMA, GAMMA, "isp_eval_gamma")                                          \
    X(ISP_EVAL_MODULE_ADAPTIVE_GAMMA, ADAPTIVE_GAMMA, ADAPTIVE_GAMMA, "isp_eval_adaptive_gamma")      \
    X(ISP_EVAL_MODULE_COLOR_TRANSFORM, COLOR_TRANSFORM, COLOR_TRANSFORM,                              \
      "isp_eval_color_transform")                                                                     \
    X(ISP_EVAL_MODULE_DEHAZE, DEHAZE, DEHAZE, "isp_eval_dehaze")                                      \
    X(ISP_EVAL_MODULE_TEMPERATURE_COMPENSATION, TEMPERATURE_COMPENSATION, TEMPERATURE_COMPENSATION,  \
      "isp_eval_temperature_compensation")                                                          \
    X(ISP_EVAL_MODULE_FALSE_COLOR_CHART, FALSE_COLOR_CHART, FALSE_COLOR_CHART,                        \
      "isp_eval_false_color_chart")                                                                 \
    X(ISP_EVAL_MODULE_LUMA_NR_MULTIFRAME, LUMA_NR_MULTIFRAME, LUMA_NR_MULTIFRAME,                     \
      "isp_eval_luma_nr_multiframe")                                                                \
    X(ISP_EVAL_MODULE_CHROMA_NR_MULTIFRAME, CHROMA_NR_MULTIFRAME, CHROMA_NR_MULTIFRAME,                \
      "isp_eval_chroma_nr_multiframe")

#define ISP_EVAL_CLI_MODULE_ENTRY(module_, fn_tag, have_tag, library_)                                \
    {                                                                                                 \
        (module_), ISP_EVAL_CLI_FN_LOOKUP(fn_tag, have_tag),                                          \
            ISP_EVAL_CLI_HAVE_VALUE(have_tag) != 0, (library_)                                        \
    },

static const cli_module_entry g_cli_modules[] = {
    ISP_EVAL_CLI_MODULE_TABLE(ISP_EVAL_CLI_MODULE_ENTRY)
};

static const cli_module_entry *find_cli_module(isp_eval_module module)
{
    size_t i;

    for (i = 0; i < sizeof(g_cli_modules) / sizeof(g_cli_modules[0]); ++i) {
        if (g_cli_modules[i].module == module) {
            return &g_cli_modules[i];
        }
    }
    return NULL;
}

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
    const cli_module_entry *entry = find_cli_module(module);

    return entry != NULL && entry->available && entry->evaluate != NULL;
}

static int dispatch_module(const isp_eval_eval_input *input, isp_eval_module_result *result, isp_eval_error *err)
{
    isp_eval_status status = ISP_EVAL_ERR_UNSUPPORTED;
    char message[ISP_EVAL_REASON_MAX];
    const cli_module_entry *entry;

    isp_eval_error_clear(err);
    entry = find_cli_module(input->manifest->module);
    if (entry == NULL) {
        (void)isp_eval_error_set(err, ISP_EVAL_ERR_UNSUPPORTED, "unknown module in manifest");
    } else if (!entry->available || entry->evaluate == NULL) {
        (void)snprintf(message, sizeof(message), "module '%s' is not available in this build (missing %s)",
                       isp_eval_module_name(entry->module), entry->library);
        message[sizeof(message) - 1] = '\0';
        (void)isp_eval_error_set(err, ISP_EVAL_ERR_UNSUPPORTED, message);
    } else {
        status = entry->evaluate(input, result, err);
        if (status == ISP_EVAL_OK && isp_eval_p0_is_module(entry->module) &&
            (result->module != entry->module || result->verdict_reason[0] == '\0')) {
            status = isp_eval_error_set(err, ISP_EVAL_ERR_INTERNAL, "enhanced evaluator returned an incomplete result");
        }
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
        const cli_module_entry *entry = find_cli_module(manifest.module);

        if (entry != NULL && isp_eval_p0_is_module(manifest.module)) {
            (void)snprintf(message, sizeof(message),
                           "module '%s' is not available in this build (missing %s); no report was written",
                           isp_eval_module_name(manifest.module), entry->library);
        } else {
            (void)snprintf(message, sizeof(message),
                           "module '%s' is not available in this build (missing module library); no report was written",
                           isp_eval_module_name(manifest.module));
        }
        message[sizeof(message) - 1] = '\0';
        print_error(message);
        return ISP_EVAL_CLI_EXIT_INPUT;
    }
    if (isp_eval_p0_is_module(manifest.module)) {
        status = isp_eval_p0_check_file_budget(&manifest, &err);
        if (status != ISP_EVAL_OK) {
            print_isp_error("enhanced input budget", opts->manifest_path, &err, status);
            return ISP_EVAL_CLI_EXIT_INPUT;
        }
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
    if (isp_eval_p0_is_module(manifest.module)) {
        /* The crop writer reopens the arms; do not keep duplicate frame buffers. */
        close_sources(&arm_a, &arm_b, refs);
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

static int cli_trace(const isp_eval_cli_options *opts)
{
#if !ISP_EVAL_CLI_HAVE_TRACE_IO
    (void)opts;
    print_error("trace evaluation is not available in this build (missing trace parser/output library); "
                "no report was written");
    return ISP_EVAL_CLI_EXIT_INPUT;
#else
    isp_eval_error err;
    isp_eval_status status;
    char message[ISP_EVAL_REASON_MAX + 64];

    isp_eval_error_clear(&err);
    status = isp_eval_trace_run_file(opts->manifest_path, opts->output_dir, &err);
    if (status == ISP_EVAL_OK) {
        return ISP_EVAL_CLI_EXIT_OK;
    }
    (void)snprintf(message, sizeof(message), "trace '%s': %s", opts->manifest_path,
                   (err.message[0] != '\0') ? err.message : isp_eval_status_name(status));
    message[sizeof(message) - 1] = '\0';
    print_error(message);
    if (status == ISP_EVAL_ERR_INTERNAL || status == ISP_EVAL_ERR_NO_MEMORY) {
        return ISP_EVAL_CLI_EXIT_EVALUATOR;
    }
    return ISP_EVAL_CLI_EXIT_INPUT;
#endif
}

static int cli_report(const isp_eval_cli_options *opts)
{
#if !ISP_EVAL_CLI_HAVE_HTML_REPORT
    (void)opts;
    print_error("HTML report generation is not available in this build (missing HTML report presentation library); "
                "no HTML was written");
    return ISP_EVAL_CLI_EXIT_INPUT;
#elif !ISP_EVAL_CLI_HAVE_HTML_PARSE || !ISP_EVAL_CLI_HAVE_HTML_IMAGE
    (void)opts;
    print_error("HTML report generation is not available in this build (missing HTML report parser/image library); "
                "no HTML was written");
    return ISP_EVAL_CLI_EXIT_INPUT;
#else
    isp_eval_html_report report;
    isp_eval_html_images images;
    isp_eval_error err;
    isp_eval_status status;
    char message[ISP_EVAL_REASON_MAX + 128];

    isp_eval_html_report_init(&report);
    isp_eval_html_images_init(&images);
    isp_eval_error_clear(&err);
    status = isp_eval_html_parse_directory(opts->input_dir, &report, &err);
    if (status == ISP_EVAL_OK) {
        isp_eval_error_clear(&err);
        status = isp_eval_html_load_crop_images(opts->input_dir, &report, &images, &err);
    }
    if (status == ISP_EVAL_OK) {
        isp_eval_error_clear(&err);
        status = isp_eval_html_write_file(&report, &images, opts->output_dir, &err);
    }
    if (status != ISP_EVAL_OK) {
        (void)snprintf(message, sizeof(message), "report '%s': %s", opts->input_dir,
                       (err.message[0] != '\0') ? err.message : isp_eval_status_name(status));
        message[sizeof(message) - 1] = '\0';
        print_error(message);
    }
    isp_eval_html_images_free(&images);
    isp_eval_html_report_free(&report);
    if (status == ISP_EVAL_OK) {
        return ISP_EVAL_CLI_EXIT_OK;
    }
    if (status == ISP_EVAL_ERR_INTERNAL || status == ISP_EVAL_ERR_NO_MEMORY) {
        return ISP_EVAL_CLI_EXIT_EVALUATOR;
    }
    return ISP_EVAL_CLI_EXIT_INPUT;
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
    case ISP_EVAL_CLI_CMD_TRACE:
        return cli_trace(&opts);
    case ISP_EVAL_CLI_CMD_REPORT:
        return cli_report(&opts);
    default:
        print_error("internal error: unknown command");
        return ISP_EVAL_CLI_EXIT_USAGE;
    }
}
