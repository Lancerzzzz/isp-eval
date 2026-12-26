if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_false_color test_false_color.c)
target_link_libraries(isp_eval_test_false_color PRIVATE isp_eval_false_color isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_false_color)

add_test(NAME false_color.analysis COMMAND isp_eval_test_false_color)
