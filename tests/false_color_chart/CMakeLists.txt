if(NOT BUILD_TESTING OR NOT TARGET isp_eval_false_color_chart)
    return()
endif()

add_executable(isp_eval_test_false_color_chart test_false_color_chart.c)
target_link_libraries(isp_eval_test_false_color_chart PRIVATE isp_eval_false_color_chart)
isp_eval_enable_warnings(isp_eval_test_false_color_chart)
add_test(NAME false_color_chart.analysis COMMAND isp_eval_test_false_color_chart)
