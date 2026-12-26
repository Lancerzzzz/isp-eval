if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_trace_awb_stats test_trace_awb_stats.c)
target_link_libraries(isp_eval_test_trace_awb_stats PRIVATE isp_eval_trace_awb_stats isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_trace_awb_stats)

add_test(NAME trace_awb_stats.positive COMMAND isp_eval_test_trace_awb_stats positive)
add_test(NAME trace_awb_stats.negative COMMAND isp_eval_test_trace_awb_stats negative)
add_test(NAME trace_awb_stats.format COMMAND isp_eval_test_trace_awb_stats format)
