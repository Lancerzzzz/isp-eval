if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_color_to_gray test_color_to_gray.c)
target_link_libraries(isp_eval_test_color_to_gray PRIVATE isp_eval_color_to_gray isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_color_to_gray)

add_test(NAME color_to_gray.analysis COMMAND isp_eval_test_color_to_gray)
