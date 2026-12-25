if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_synth
    test_synth.c
    ${PROJECT_SOURCE_DIR}/tools/synth/synth_cases.c
    ${PROJECT_SOURCE_DIR}/tools/synth/synth_render.c
)
target_include_directories(isp_eval_test_synth PRIVATE "${PROJECT_SOURCE_DIR}/tools/synth")
isp_eval_enable_warnings(isp_eval_test_synth)

add_test(NAME synth.selfcheck COMMAND isp_eval_test_synth)
set_tests_properties(synth.selfcheck PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

add_test(NAME synth.cli_generate COMMAND isp_eval_synth --out "${CMAKE_CURRENT_BINARY_DIR}/cli_out")
set_tests_properties(synth.cli_generate PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

add_test(NAME synth.cli_verify COMMAND isp_eval_test_synth --verify "${CMAKE_CURRENT_BINARY_DIR}/cli_out")
set_tests_properties(synth.cli_verify PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}" DEPENDS synth.cli_generate)

add_test(NAME synth.cli_usage_error COMMAND isp_eval_synth)
set_tests_properties(synth.cli_usage_error PROPERTIES WILL_FAIL TRUE)

add_test(NAME synth.cli_unknown_option COMMAND isp_eval_synth --bogus)
set_tests_properties(synth.cli_unknown_option PROPERTIES WILL_FAIL TRUE)

add_test(NAME synth.cli_missing_out_value COMMAND isp_eval_synth --out)
set_tests_properties(synth.cli_missing_out_value PROPERTIES WILL_FAIL TRUE)
