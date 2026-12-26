if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_trace_dummy test_trace_dummy.c)
target_link_libraries(isp_eval_test_trace_dummy PRIVATE isp_eval_trace_dummy isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_trace_dummy)

add_test(NAME trace_dummy.analysis COMMAND isp_eval_test_trace_dummy)
