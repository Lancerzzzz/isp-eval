if(NOT BUILD_TESTING)
    return()
endif()

set(ISP_EVAL_SYNTH_DETAIL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../tools/synth_detail")

add_executable(isp_eval_test_synth_detail
    test_synth_detail.c
    ${ISP_EVAL_SYNTH_DETAIL_DIR}/synth_detail_cases.c
    ${ISP_EVAL_SYNTH_DETAIL_DIR}/synth_detail_render.c
)
target_include_directories(isp_eval_test_synth_detail PRIVATE "${ISP_EVAL_SYNTH_DETAIL_DIR}")
isp_eval_enable_warnings(isp_eval_test_synth_detail)

add_test(NAME synth_detail.selfcheck COMMAND isp_eval_test_synth_detail)
set_tests_properties(synth_detail.selfcheck PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

add_test(NAME synth_detail.cli_generate COMMAND isp_eval_synth_detail --out "${CMAKE_CURRENT_BINARY_DIR}/cli_out")
set_tests_properties(synth_detail.cli_generate PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

add_test(NAME synth_detail.cli_verify COMMAND isp_eval_test_synth_detail --verify "${CMAKE_CURRENT_BINARY_DIR}/cli_out")
set_tests_properties(synth_detail.cli_verify PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" DEPENDS synth_detail.cli_generate)

add_test(NAME synth_detail.cli_usage_error COMMAND isp_eval_synth_detail)
set_tests_properties(synth_detail.cli_usage_error PROPERTIES WILL_FAIL TRUE)

add_test(NAME synth_detail.cli_unknown_option COMMAND isp_eval_synth_detail --bogus)
set_tests_properties(synth_detail.cli_unknown_option PROPERTIES WILL_FAIL TRUE)

add_test(NAME synth_detail.cli_missing_out_value COMMAND isp_eval_synth_detail --out)
set_tests_properties(synth_detail.cli_missing_out_value PROPERTIES WILL_FAIL TRUE)

add_test(NAME synth_detail.cli_duplicate_out COMMAND isp_eval_synth_detail --out a --out b)
set_tests_properties(synth_detail.cli_duplicate_out PROPERTIES WILL_FAIL TRUE)

add_test(NAME synth_detail.cli_help COMMAND isp_eval_synth_detail --help)
set_tests_properties(synth_detail.cli_help PROPERTIES PASS_REGULAR_EXPRESSION "Usage: isp_eval_synth_detail")

add_test(NAME synth_detail.cli_version COMMAND isp_eval_synth_detail --version)
set_tests_properties(synth_detail.cli_version PROPERTIES PASS_REGULAR_EXPRESSION "0\\.2\\.0")
