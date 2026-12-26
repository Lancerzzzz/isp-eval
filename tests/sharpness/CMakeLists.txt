if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_sharpness test_sharpness.c)
target_link_libraries(isp_eval_test_sharpness PRIVATE isp_eval_sharpness isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_sharpness)

add_test(NAME sharpness.analysis COMMAND isp_eval_test_sharpness)
