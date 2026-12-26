if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_color_transform test_color_transform.c)
target_link_libraries(isp_eval_test_color_transform PRIVATE isp_eval_color_transform isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_color_transform)

add_test(NAME color_transform.analysis COMMAND isp_eval_test_color_transform)
