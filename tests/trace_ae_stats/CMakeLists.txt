if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_trace_ae_stats test_trace_ae_stats.c)
target_link_libraries(isp_eval_test_trace_ae_stats PRIVATE isp_eval_trace_ae_stats isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_trace_ae_stats)

add_test(NAME trace_ae_stats.positive COMMAND isp_eval_test_trace_ae_stats positive)
add_test(NAME trace_ae_stats.negative COMMAND isp_eval_test_trace_ae_stats negative)
add_test(NAME trace_ae_stats.boundary COMMAND isp_eval_test_trace_ae_stats boundary)
add_test(NAME trace_ae_stats.hardware COMMAND isp_eval_test_trace_ae_stats hardware)
