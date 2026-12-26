if(NOT BUILD_TESTING)
    return()
endif()

set(ISP_EVAL_SYNTH_OPTICS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../tools/synth_optics")

add_executable(isp_eval_test_synth_optics
    test_synth_optics.c
    ${ISP_EVAL_SYNTH_OPTICS_DIR}/synth_optics_cases.c
    ${ISP_EVAL_SYNTH_OPTICS_DIR}/synth_optics_render.c
)
target_include_directories(isp_eval_test_synth_optics PRIVATE "${ISP_EVAL_SYNTH_OPTICS_DIR}")

if(COMMAND isp_eval_enable_warnings)
    isp_eval_enable_warnings(isp_eval_test_synth_optics)
elseif(MSVC)
    target_compile_options(isp_eval_test_synth_optics PRIVATE /W4)
else()
    target_compile_options(isp_eval_test_synth_optics PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME synth_optics.selfcheck COMMAND isp_eval_test_synth_optics)
set_tests_properties(synth_optics.selfcheck PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

add_test(NAME synth_optics.cli_generate COMMAND isp_eval_synth_optics --out "${CMAKE_CURRENT_BINARY_DIR}/cli_out")
set_tests_properties(synth_optics.cli_generate PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

add_test(NAME synth_optics.cli_verify COMMAND isp_eval_test_synth_optics --verify "${CMAKE_CURRENT_BINARY_DIR}/cli_out")
set_tests_properties(synth_optics.cli_verify PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    DEPENDS synth_optics.cli_generate)

add_test(NAME synth_optics.cli_usage_error COMMAND isp_eval_synth_optics)
set_tests_properties(synth_optics.cli_usage_error PROPERTIES WILL_FAIL TRUE)

add_test(NAME synth_optics.cli_unknown_option COMMAND isp_eval_synth_optics --bogus)
set_tests_properties(synth_optics.cli_unknown_option PROPERTIES WILL_FAIL TRUE)

add_test(NAME synth_optics.cli_missing_out_value COMMAND isp_eval_synth_optics --out)
set_tests_properties(synth_optics.cli_missing_out_value PROPERTIES WILL_FAIL TRUE)

add_test(NAME synth_optics.cli_empty_out_value COMMAND isp_eval_synth_optics --out=)
set_tests_properties(synth_optics.cli_empty_out_value PROPERTIES WILL_FAIL TRUE)

add_test(NAME synth_optics.cli_duplicate_out COMMAND isp_eval_synth_optics --out a --out b)
set_tests_properties(synth_optics.cli_duplicate_out PROPERTIES WILL_FAIL TRUE)

add_test(NAME synth_optics.cli_help COMMAND isp_eval_synth_optics --help)
set_tests_properties(synth_optics.cli_help PROPERTIES PASS_REGULAR_EXPRESSION "Usage: isp_eval_synth_optics")

add_test(NAME synth_optics.cli_version COMMAND isp_eval_synth_optics --version)
set_tests_properties(synth_optics.cli_version PROPERTIES PASS_REGULAR_EXPRESSION "0\\.3\\.0")
