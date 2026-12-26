if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_trace_init_gain test_trace_init_gain.c)
target_link_libraries(isp_eval_test_trace_init_gain PRIVATE isp_eval_trace_init_gain isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_trace_init_gain)

add_test(NAME trace_init_gain.analysis COMMAND isp_eval_test_trace_init_gain)
