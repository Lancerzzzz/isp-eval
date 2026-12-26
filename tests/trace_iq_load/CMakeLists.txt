if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_trace_iq_load test_trace_iq_load.c)
target_link_libraries(isp_eval_test_trace_iq_load PRIVATE isp_eval_trace_iq_load isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_trace_iq_load)

add_test(NAME trace_iq_load.analysis COMMAND isp_eval_test_trace_iq_load)
