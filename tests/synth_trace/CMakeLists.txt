if(NOT BUILD_TESTING)
    return()
endif()

set(ISP_EVAL_SYNTH_TRACE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../tools/synth_trace")

add_executable(isp_eval_test_synth_trace
    test_synth_trace.c
    ${ISP_EVAL_SYNTH_TRACE_DIR}/synth_trace_cases.c
    ${ISP_EVAL_SYNTH_TRACE_DIR}/synth_trace_render.c
)
target_include_directories(isp_eval_test_synth_trace PRIVATE "${ISP_EVAL_SYNTH_TRACE_DIR}")
if(TARGET isp_eval_core)
    target_link_libraries(isp_eval_test_synth_trace PRIVATE isp_eval_core)
    target_compile_definitions(isp_eval_test_synth_trace PRIVATE TEST_HAVE_TRACE_HEADER=1)
else()
    target_include_directories(isp_eval_test_synth_trace PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../../include")
endif()

if(COMMAND isp_eval_enable_warnings)
    isp_eval_enable_warnings(isp_eval_test_synth_trace)
elseif(MSVC)
    target_compile_options(isp_eval_test_synth_trace PRIVATE /W4)
else()
    target_compile_options(isp_eval_test_synth_trace PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_test(NAME synth_trace.selfcheck COMMAND isp_eval_test_synth_trace)
set_tests_properties(synth_trace.selfcheck PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

add_test(NAME synth_trace.cli_generate COMMAND isp_eval_synth_trace --out "${CMAKE_CURRENT_BINARY_DIR}/cli_out")
set_tests_properties(synth_trace.cli_generate PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")

add_test(NAME synth_trace.cli_verify COMMAND isp_eval_test_synth_trace --verify "${CMAKE_CURRENT_BINARY_DIR}/cli_out")
set_tests_properties(synth_trace.cli_verify PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
    DEPENDS synth_trace.cli_generate)

add_test(NAME synth_trace.cli_usage_error COMMAND isp_eval_synth_trace)
set_tests_properties(synth_trace.cli_usage_error PROPERTIES WILL_FAIL TRUE)

add_test(NAME synth_trace.cli_unknown_option COMMAND isp_eval_synth_trace --bogus)
set_tests_properties(synth_trace.cli_unknown_option PROPERTIES WILL_FAIL TRUE)

add_test(NAME synth_trace.cli_missing_out_value COMMAND isp_eval_synth_trace --out)
set_tests_properties(synth_trace.cli_missing_out_value PROPERTIES WILL_FAIL TRUE)

add_test(NAME synth_trace.cli_empty_out_value COMMAND isp_eval_synth_trace --out=)
set_tests_properties(synth_trace.cli_empty_out_value PROPERTIES WILL_FAIL TRUE)

add_test(NAME synth_trace.cli_duplicate_out COMMAND isp_eval_synth_trace --out a --out b)
set_tests_properties(synth_trace.cli_duplicate_out PROPERTIES WILL_FAIL TRUE)

add_test(NAME synth_trace.cli_help COMMAND isp_eval_synth_trace --help)
set_tests_properties(synth_trace.cli_help PROPERTIES PASS_REGULAR_EXPRESSION "Usage: isp_eval_synth_trace")

add_test(NAME synth_trace.cli_version COMMAND isp_eval_synth_trace --version)
set_tests_properties(synth_trace.cli_version PROPERTIES PASS_REGULAR_EXPRESSION "0\\.5\\.0")

# Repeatable integration check against the real trace evaluators when all 15
# module libraries are present in this build. Generator/tests only; does not
# modify evaluators or QA.
set(ISP_EVAL_TRACE_EVAL_TARGETS
    isp_eval_trace_rgbir
    isp_eval_trace_ae_stats
    isp_eval_trace_ae_control
    isp_eval_trace_ae_flicker
    isp_eval_trace_ae_policy
    isp_eval_trace_awb_stats
    isp_eval_trace_awb_control
    isp_eval_trace_af_query
    isp_eval_trace_af_window
    isp_eval_trace_af_search
    isp_eval_trace_init_gain
    isp_eval_trace_bypass
    isp_eval_trace_iq_load
    isp_eval_trace_dummy
    isp_eval_trace_day_night
)
set(ISP_EVAL_TRACE_EVAL_ALL_AVAILABLE TRUE)
foreach(eval_target IN LISTS ISP_EVAL_TRACE_EVAL_TARGETS)
    if(NOT TARGET ${eval_target})
        set(ISP_EVAL_TRACE_EVAL_ALL_AVAILABLE FALSE)
    endif()
endforeach()

if(ISP_EVAL_TRACE_EVAL_ALL_AVAILABLE AND TARGET isp_eval_core)
    add_executable(isp_eval_test_synth_trace_evaluator
        test_trace_evaluator.c
        ${ISP_EVAL_SYNTH_TRACE_DIR}/synth_trace_cases.c
        ${ISP_EVAL_SYNTH_TRACE_DIR}/synth_trace_render.c
    )
    target_include_directories(isp_eval_test_synth_trace_evaluator PRIVATE "${ISP_EVAL_SYNTH_TRACE_DIR}")
    target_link_libraries(isp_eval_test_synth_trace_evaluator PRIVATE
        ${ISP_EVAL_TRACE_EVAL_TARGETS}
        isp_eval_core
    )
    if(COMMAND isp_eval_enable_warnings)
        isp_eval_enable_warnings(isp_eval_test_synth_trace_evaluator)
    elseif(MSVC)
        target_compile_options(isp_eval_test_synth_trace_evaluator PRIVATE /W4)
    else()
        target_compile_options(isp_eval_test_synth_trace_evaluator PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    add_test(NAME synth_trace.evaluator_match COMMAND isp_eval_test_synth_trace_evaluator)
    set_tests_properties(synth_trace.evaluator_match PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
endif()
