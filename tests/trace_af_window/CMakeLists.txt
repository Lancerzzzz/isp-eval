if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_trace_af_window test_trace_af_window.c)
target_link_libraries(isp_eval_test_trace_af_window PRIVATE isp_eval_trace_af_window isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_trace_af_window)

add_test(NAME trace_af_window.analysis COMMAND isp_eval_test_trace_af_window)
