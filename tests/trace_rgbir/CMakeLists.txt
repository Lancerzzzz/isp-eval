if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_trace_rgbir test_trace_rgbir.c)
target_link_libraries(isp_eval_test_trace_rgbir PRIVATE isp_eval_trace_rgbir isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_trace_rgbir)

add_test(NAME trace_rgbir.evaluator COMMAND isp_eval_test_trace_rgbir)
