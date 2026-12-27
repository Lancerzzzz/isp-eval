# W1 CLI (target: isp_eval). Pure C11, own directory only.
#
# The CLI is always built. Dependencies that have not merged yet are detected
# at configure time (targets are defined earlier in the top-level subdir list):
#   - isp_eval_io      (W2: manifest loader + NV12/PPM file sources)
#   - isp_eval_report  (W8)
#   - module libraries listed in ISP_EVAL_MODULE_STREAMS (top-level CMake:
#     3dnr, hdrwdr, alsc, ccm, demosaic and optional next-batch modules
#     luma_nr, chroma_nr, sharpness, dpc, despike)
# Missing dependencies compile an honest "unsupported build" branch: argument
# parsing/usage/exit-code handling still works and `run` exits 3 with a clear
# error instead of writing a partial or fake report. Once every target exists,
# the full scheduling path is compiled and linked automatically.

set(ISP_EVAL_CLI_GIT_COMMIT "unknown")
find_package(Git QUIET)
if(GIT_FOUND AND EXISTS "${PROJECT_SOURCE_DIR}/.git")
    execute_process(
        COMMAND "${GIT_EXECUTABLE}" rev-parse --short=12 HEAD
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
        OUTPUT_VARIABLE ISP_EVAL_CLI_GIT_OUTPUT
        OUTPUT_STRIP_TRAILING_WHITESPACE
        ERROR_QUIET
        RESULT_VARIABLE ISP_EVAL_CLI_GIT_RESULT
    )
    if(ISP_EVAL_CLI_GIT_RESULT EQUAL 0 AND NOT ISP_EVAL_CLI_GIT_OUTPUT STREQUAL "")
        set(ISP_EVAL_CLI_GIT_COMMIT "${ISP_EVAL_CLI_GIT_OUTPUT}")
    endif()
endif()

add_library(isp_eval_cli_args STATIC cli_args.c)
target_link_libraries(isp_eval_cli_args PUBLIC isp_eval_core)
target_include_directories(isp_eval_cli_args PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(isp_eval_cli_args PUBLIC "ISP_EVAL_CLI_GIT_COMMIT=\"${ISP_EVAL_CLI_GIT_COMMIT}\"")
isp_eval_enable_warnings(isp_eval_cli_args)

set(ISP_EVAL_CLI_AVAIL_DEFS)
set(ISP_EVAL_CLI_EXTRA_LIBS)
set(ISP_EVAL_CLI_MISSING)

if(TARGET isp_eval_io)
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_IO=1)
    list(APPEND ISP_EVAL_CLI_EXTRA_LIBS isp_eval_io)
else()
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_IO=0)
    list(APPEND ISP_EVAL_CLI_MISSING isp_eval_io)
endif()

# Module stream list is defined once in the top-level CMakeLists.txt; fall back
# to the same list for standalone use. One loop replaces per-module blocks.
if(NOT DEFINED ISP_EVAL_MODULE_STREAMS)
    set(ISP_EVAL_MODULE_STREAMS
        3dnr
        hdrwdr
        alsc
        ccm
        demosaic
        luma_nr
        chroma_nr
        sharpness
        dpc
        despike
        obc
        lsc
        crosstalk
        false_color
        pfc
        color_to_gray
        hsv
        saturation
        contrast_brightness
        gamma
        adaptive_gamma
        color_transform
        dehaze
        temperature_compensation
        false_color_chart
        luma_nr_multiframe
        chroma_nr_multiframe
    )
endif()
foreach(module_stream IN LISTS ISP_EVAL_MODULE_STREAMS)
    string(TOUPPER "${module_stream}" module_upper)
    if(TARGET isp_eval_${module_stream})
        list(APPEND ISP_EVAL_CLI_AVAIL_DEFS "ISP_EVAL_CLI_HAVE_${module_upper}=1")
        list(APPEND ISP_EVAL_CLI_EXTRA_LIBS "isp_eval_${module_stream}")
    else()
        list(APPEND ISP_EVAL_CLI_AVAIL_DEFS "ISP_EVAL_CLI_HAVE_${module_upper}=0")
        list(APPEND ISP_EVAL_CLI_MISSING "isp_eval_${module_stream}")
    endif()
endforeach()
if(TARGET isp_eval_report)
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_REPORT=1)
    list(APPEND ISP_EVAL_CLI_EXTRA_LIBS isp_eval_report)
else()
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_REPORT=0)
    list(APPEND ISP_EVAL_CLI_MISSING isp_eval_report)
endif()
if(TARGET isp_eval_trace_io)
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_TRACE_IO=1)
    list(APPEND ISP_EVAL_CLI_EXTRA_LIBS isp_eval_trace_io)
else()
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_TRACE_IO=0)
endif()

# v0.6 offline HTML report (`report` subcommand). The presentation library is
# owned by the HTML report stream; parser and image-embedding streams are
# optional targets that plug in automatically once their directories exist.
set(ISP_EVAL_CLI_HTML_MISSING)
if(TARGET isp_eval_html_parse)
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_HTML_PARSE=1)
    list(APPEND ISP_EVAL_CLI_EXTRA_LIBS isp_eval_html_parse)
else()
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_HTML_PARSE=0)
    list(APPEND ISP_EVAL_CLI_HTML_MISSING isp_eval_html_parse)
endif()
if(TARGET isp_eval_html_image)
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_HTML_IMAGE=1)
    list(APPEND ISP_EVAL_CLI_EXTRA_LIBS isp_eval_html_image)
else()
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_HTML_IMAGE=0)
    list(APPEND ISP_EVAL_CLI_HTML_MISSING isp_eval_html_image)
endif()
if(TARGET isp_eval_html_report)
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_HTML_REPORT=1)
    list(APPEND ISP_EVAL_CLI_EXTRA_LIBS isp_eval_html_report)
else()
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_HTML_REPORT=0)
    list(APPEND ISP_EVAL_CLI_HTML_MISSING isp_eval_html_report)
endif()

add_executable(isp_eval cli_main.c)
target_link_libraries(isp_eval PRIVATE isp_eval_cli_args ${ISP_EVAL_CLI_EXTRA_LIBS} isp_eval_core)
target_compile_definitions(isp_eval PRIVATE ${ISP_EVAL_CLI_AVAIL_DEFS})
isp_eval_enable_warnings(isp_eval)

if(ISP_EVAL_CLI_MISSING)
    message(STATUS "isp_eval CLI: partial build; missing target(s): ${ISP_EVAL_CLI_MISSING}")
    message(STATUS "isp_eval CLI: 'run' exits 3 with an explicit unsupported-build error for unavailable dependencies")
else()
    message(STATUS "isp_eval CLI: all dependency targets available (full build)")
endif()
if(NOT TARGET isp_eval_trace_io)
    message(STATUS "isp_eval CLI: trace subcommand unavailable (missing isp_eval_trace_io); image run is unaffected")
endif()
if(ISP_EVAL_CLI_HTML_MISSING)
    message(STATUS "isp_eval CLI: report HTML generation unavailable (missing target(s): ${ISP_EVAL_CLI_HTML_MISSING}); "
                   "'report' exits 3 with an explicit missing-dependency error; run/trace are unaffected")
else()
    message(STATUS "isp_eval CLI: report HTML generation enabled (isp_eval_html_report + parser + image libraries)")
endif()
