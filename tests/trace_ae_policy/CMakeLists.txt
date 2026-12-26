if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_trace_ae_policy test_trace_ae_policy.c)
target_link_libraries(isp_eval_test_trace_ae_policy PRIVATE isp_eval_trace_ae_policy isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_trace_ae_policy)

add_test(NAME trace_ae_policy.positive COMMAND isp_eval_test_trace_ae_policy positive)
add_test(NAME trace_ae_policy.negative COMMAND isp_eval_test_trace_ae_policy negative)
add_test(NAME trace_ae_policy.boundary COMMAND isp_eval_test_trace_ae_policy boundary)
add_test(NAME trace_ae_policy.hardware COMMAND isp_eval_test_trace_ae_policy hardware)
