if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_trace_day_night test_trace_day_night.c)
target_link_libraries(isp_eval_test_trace_day_night PRIVATE isp_eval_trace_day_night isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_trace_day_night)

add_test(NAME trace_day_night.analysis COMMAND isp_eval_test_trace_day_night)
