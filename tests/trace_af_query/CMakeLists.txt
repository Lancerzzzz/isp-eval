if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_trace_af_query test_trace_af_query.c)
target_link_libraries(isp_eval_test_trace_af_query PRIVATE isp_eval_trace_af_query isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_trace_af_query)

add_test(NAME trace_af_query.analysis COMMAND isp_eval_test_trace_af_query)
