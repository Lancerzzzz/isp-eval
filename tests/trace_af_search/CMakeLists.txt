if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_trace_af_search test_trace_af_search.c)
target_link_libraries(isp_eval_test_trace_af_search PRIVATE isp_eval_trace_af_search isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_trace_af_search)

add_test(NAME trace_af_search.analysis COMMAND isp_eval_test_trace_af_search)
