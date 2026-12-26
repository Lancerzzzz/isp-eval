if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_trace_bypass test_trace_bypass.c)
target_link_libraries(isp_eval_test_trace_bypass PRIVATE isp_eval_trace_bypass isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_trace_bypass)

add_test(NAME trace_bypass.analysis COMMAND isp_eval_test_trace_bypass)
