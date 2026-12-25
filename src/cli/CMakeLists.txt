# W1 CLI (target: isp_eval). Pure C11, own directory only.
#
# The CLI is always built. Dependencies that have not merged yet are detected
# at configure time (targets are defined earlier in the top-level subdir list):
#   - isp_eval_io      (W2: manifest loader + NV12/PPM file sources)
#   - isp_eval_3dnr    (W3)
#   - isp_eval_hdrwdr  (W4: HDR + WDR)
#   - isp_eval_alsc    (W5)
#   - isp_eval_ccm     (W6)
#   - isp_eval_demosaic(W7)
#   - isp_eval_report  (W8)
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
if(TARGET isp_eval_3dnr)
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_3DNR=1)
    list(APPEND ISP_EVAL_CLI_EXTRA_LIBS isp_eval_3dnr)
else()
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_3DNR=0)
    list(APPEND ISP_EVAL_CLI_MISSING isp_eval_3dnr)
endif()
if(TARGET isp_eval_hdrwdr)
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_HDRWDR=1)
    list(APPEND ISP_EVAL_CLI_EXTRA_LIBS isp_eval_hdrwdr)
else()
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_HDRWDR=0)
    list(APPEND ISP_EVAL_CLI_MISSING isp_eval_hdrwdr)
endif()
if(TARGET isp_eval_alsc)
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_ALSC=1)
    list(APPEND ISP_EVAL_CLI_EXTRA_LIBS isp_eval_alsc)
else()
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_ALSC=0)
    list(APPEND ISP_EVAL_CLI_MISSING isp_eval_alsc)
endif()
if(TARGET isp_eval_ccm)
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_CCM=1)
    list(APPEND ISP_EVAL_CLI_EXTRA_LIBS isp_eval_ccm)
else()
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_CCM=0)
    list(APPEND ISP_EVAL_CLI_MISSING isp_eval_ccm)
endif()
if(TARGET isp_eval_demosaic)
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_DEMOSAIC=1)
    list(APPEND ISP_EVAL_CLI_EXTRA_LIBS isp_eval_demosaic)
else()
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_DEMOSAIC=0)
    list(APPEND ISP_EVAL_CLI_MISSING isp_eval_demosaic)
endif()
if(TARGET isp_eval_report)
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_REPORT=1)
    list(APPEND ISP_EVAL_CLI_EXTRA_LIBS isp_eval_report)
else()
    list(APPEND ISP_EVAL_CLI_AVAIL_DEFS ISP_EVAL_CLI_HAVE_REPORT=0)
    list(APPEND ISP_EVAL_CLI_MISSING isp_eval_report)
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
