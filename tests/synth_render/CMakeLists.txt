if(NOT BUILD_TESTING)
    return()
endif()

set(ISP_EVAL_SYNTH_RENDER_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../tools/synth_render")

add_executable(isp_eval_test_synth_render
    test_synth_render.c
    ${ISP_EVAL_SYNTH_RENDER_DIR}/synth_render_cases.c
    ${ISP_EVAL_SYNTH_RENDER_DIR}/synth_render_render.c
)
target_include_directories(isp_eval_test_synth_render PRIVATE "${ISP_EVAL_SYNTH_RENDER_DIR}")

if(COMMAND isp_eval_enable_warnings)
    isp_eval_enable_warnings(isp_eval_test_synth_render)
elseif(MSVC)
    target_compile_options(isp_eval_test_synth_render PRIVATE /W4)
else()
    target_compile_options(isp_eval_test_synth_render PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME synth_render.selfcheck COMMAND isp_eval_test_synth_render)
set_tests_properties(synth_render.selfcheck PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

add_test(NAME synth_render.cli_generate COMMAND isp_eval_synth_render --out "${CMAKE_CURRENT_BINARY_DIR}/cli_out")
set_tests_properties(synth_render.cli_generate PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

add_test(NAME synth_render.cli_verify COMMAND isp_eval_test_synth_render --verify "${CMAKE_CURRENT_BINARY_DIR}/cli_out")
set_tests_properties(synth_render.cli_verify PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    DEPENDS synth_render.cli_generate)

add_test(NAME synth_render.cli_usage_error COMMAND isp_eval_synth_render)
set_tests_properties(synth_render.cli_usage_error PROPERTIES WILL_FAIL TRUE)

add_test(NAME synth_render.cli_unknown_option COMMAND isp_eval_synth_render --bogus)
set_tests_properties(synth_render.cli_unknown_option PROPERTIES WILL_FAIL TRUE)

add_test(NAME synth_render.cli_missing_out_value COMMAND isp_eval_synth_render --out)
set_tests_properties(synth_render.cli_missing_out_value PROPERTIES WILL_FAIL TRUE)

add_test(NAME synth_render.cli_empty_out_value COMMAND isp_eval_synth_render --out=)
set_tests_properties(synth_render.cli_empty_out_value PROPERTIES WILL_FAIL TRUE)

add_test(NAME synth_render.cli_duplicate_out COMMAND isp_eval_synth_render --out a --out b)
set_tests_properties(synth_render.cli_duplicate_out PROPERTIES WILL_FAIL TRUE)

add_test(NAME synth_render.cli_help COMMAND isp_eval_synth_render --help)
set_tests_properties(synth_render.cli_help PROPERTIES PASS_REGULAR_EXPRESSION "Usage: isp_eval_synth_render")

add_test(NAME synth_render.cli_version COMMAND isp_eval_synth_render --version)
set_tests_properties(synth_render.cli_version PROPERTIES PASS_REGULAR_EXPRESSION "0\\.4\\.0")
