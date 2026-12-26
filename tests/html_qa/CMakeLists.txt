if(NOT BUILD_TESTING)
    return()
endif()

# Independent v0.6 offline HTML report QA acceptance suite.
# Owns tests/html_qa only; links no product library (pure C11 standard library
# plus the CRT directory API) and drives the real CLI/generators as processes.
add_executable(isp_eval_test_html_qa
    test_html_qa.c
    qa_html_expected.c
    qa_html_util.c
    qa_html_report.c
    qa_html_check.c
    qa_html_suite.c
)
target_include_directories(isp_eval_test_html_qa PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
set_target_properties(isp_eval_test_html_qa PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
)
if(COMMAND isp_eval_enable_warnings)
    isp_eval_enable_warnings(isp_eval_test_html_qa)
elseif(MSVC)
    target_compile_options(isp_eval_test_html_qa PRIVATE /W4)
else()
    target_compile_options(isp_eval_test_html_qa PRIVATE -Wall -Wextra -Wpedantic)
endif()

foreach(dep IN ITEMS
        isp_eval
        isp_eval_synth
        isp_eval_synth_detail
        isp_eval_synth_optics
        isp_eval_synth_render
        isp_eval_synth_trace
        isp_eval_html_report
        isp_eval_html_parse
        isp_eval_html_image)
    if(TARGET ${dep})
        add_dependencies(isp_eval_test_html_qa ${dep})
    endif()
endforeach()

file(TO_CMAKE_PATH "${CMAKE_CURRENT_BINARY_DIR}" QA_HTML_BIN_FWD)
file(TO_CMAKE_PATH "${CMAKE_SOURCE_DIR}" QA_HTML_SRC_FWD)

set(QA_HTML_CLI_OK 0)
set(QA_HTML_CLI_ARG "NONE")
if(TARGET isp_eval)
    set(QA_HTML_CLI_OK 1)
    set(QA_HTML_CLI_ARG "$<TARGET_FILE:isp_eval>")
endif()

set(QA_HTML_GEN_LEGACY_ARG "NONE")
set(QA_HTML_GEN_DETAIL_ARG "NONE")
set(QA_HTML_GEN_OPTICS_ARG "NONE")
set(QA_HTML_GEN_RENDER_ARG "NONE")
set(QA_HTML_GEN_TRACE_ARG "NONE")
set(QA_HTML_ALL_GENS_OK 1)
if(TARGET isp_eval_synth)
    set(QA_HTML_GEN_LEGACY_ARG "$<TARGET_FILE:isp_eval_synth>")
else()
    set(QA_HTML_ALL_GENS_OK 0)
endif()
if(TARGET isp_eval_synth_detail)
    set(QA_HTML_GEN_DETAIL_ARG "$<TARGET_FILE:isp_eval_synth_detail>")
else()
    set(QA_HTML_ALL_GENS_OK 0)
endif()
if(TARGET isp_eval_synth_optics)
    set(QA_HTML_GEN_OPTICS_ARG "$<TARGET_FILE:isp_eval_synth_optics>")
else()
    set(QA_HTML_ALL_GENS_OK 0)
endif()
if(TARGET isp_eval_synth_render)
    set(QA_HTML_GEN_RENDER_ARG "$<TARGET_FILE:isp_eval_synth_render>")
else()
    set(QA_HTML_ALL_GENS_OK 0)
endif()
if(TARGET isp_eval_synth_trace)
    set(QA_HTML_GEN_TRACE_ARG "$<TARGET_FILE:isp_eval_synth_trace>")
else()
    set(QA_HTML_ALL_GENS_OK 0)
endif()

set(QA_HTML_PARSER_OK 0)
set(QA_HTML_IMAGE_OK 0)
set(QA_HTML_REPORT_OK 0)
if(TARGET isp_eval_html_parse)
    set(QA_HTML_PARSER_OK 1)
endif()
if(TARGET isp_eval_html_image)
    set(QA_HTML_IMAGE_OK 1)
endif()
if(TARGET isp_eval_html_report)
    set(QA_HTML_REPORT_OK 1)
endif()

set(QA_HTML_RUNTIME_OK 0)
if(QA_HTML_CLI_OK AND QA_HTML_ALL_GENS_OK AND QA_HTML_PARSER_OK AND QA_HTML_IMAGE_OK AND QA_HTML_REPORT_OK)
    set(QA_HTML_RUNTIME_OK 1)
endif()

# The frozen expectation table is always executed (no runtime dependency).
add_test(NAME html_qa.expected_table
    COMMAND isp_eval_test_html_qa --mode table)
set_tests_properties(html_qa.expected_table PROPERTIES
    WORKING_DIRECTORY "${QA_HTML_BIN_FWD}"
    TIMEOUT 60)

# CLI contract checks always run while the CLI target exists; on a partial
# build this also asserts the honest missing-dependency exit 3 / no HTML path.
add_test(NAME html_qa.cli_contract
    COMMAND isp_eval_test_html_qa --mode cli_contract
            --work "${QA_HTML_BIN_FWD}/work_cli_contract"
            --source-root "${QA_HTML_SRC_FWD}"
            --cli "${QA_HTML_CLI_ARG}"
            --cli-present ${QA_HTML_CLI_OK}
            --runtime-present ${QA_HTML_RUNTIME_OK}
            --parser-present ${QA_HTML_PARSER_OK}
            --image-present ${QA_HTML_IMAGE_OK}
            --report-present ${QA_HTML_REPORT_OK})
set_tests_properties(html_qa.cli_contract PROPERTIES
    WORKING_DIRECTORY "${QA_HTML_BIN_FWD}"
    TIMEOUT 120
    SKIP_RETURN_CODE 77)

foreach(test_suffix IN ITEMS
        image77
        trace45
        offline_move
        missing_image
        inconsistency
        chinese_escape
        crop_error)
    add_test(NAME html_qa.${test_suffix}
        COMMAND isp_eval_test_html_qa --mode ${test_suffix}
                --work "${QA_HTML_BIN_FWD}/work_${test_suffix}"
                --source-root "${QA_HTML_SRC_FWD}"
                --cli "${QA_HTML_CLI_ARG}"
                --gen-legacy "${QA_HTML_GEN_LEGACY_ARG}"
                --gen-detail "${QA_HTML_GEN_DETAIL_ARG}"
                --gen-optics "${QA_HTML_GEN_OPTICS_ARG}"
                --gen-render "${QA_HTML_GEN_RENDER_ARG}"
                --gen-trace "${QA_HTML_GEN_TRACE_ARG}"
                --cli-present ${QA_HTML_CLI_OK}
                --runtime-present ${QA_HTML_RUNTIME_OK}
                --parser-present ${QA_HTML_PARSER_OK}
                --image-present ${QA_HTML_IMAGE_OK}
                --report-present ${QA_HTML_REPORT_OK})
    set_tests_properties(html_qa.${test_suffix} PROPERTIES
        WORKING_DIRECTORY "${QA_HTML_BIN_FWD}"
        TIMEOUT 600
        SKIP_RETURN_CODE 77)
endforeach()

if(QA_HTML_RUNTIME_OK)
    message(STATUS "QA html: full runtime detected (CLI + 5 generators + html_report/parse/image targets); "
                   "enabled 77 image + 45 trace reports, offline move, missing-image, inconsistency, "
                   "Chinese/escape and crop_error suites")
else()
    message(STATUS "QA html: UNRUN/SKIPPED full-runtime suites "
                   "(cli=${QA_HTML_CLI_OK} generators=${QA_HTML_ALL_GENS_OK} "
                   "report=${QA_HTML_REPORT_OK} parse=${QA_HTML_PARSER_OK} image=${QA_HTML_IMAGE_OK}); "
                   "synthetic 77+45 HTML generation tests will return 77 (Skipped, not passed); "
                   "expected_table and cli_contract still execute")
endif()
