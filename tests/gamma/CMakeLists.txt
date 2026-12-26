if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_gamma test_gamma.c)
target_link_libraries(isp_eval_test_gamma PRIVATE isp_eval_gamma isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_gamma)

add_test(NAME gamma.positive COMMAND isp_eval_test_gamma positive)
add_test(NAME gamma.reference COMMAND isp_eval_test_gamma reference)
add_test(NAME gamma.stride COMMAND isp_eval_test_gamma stride)
add_test(NAME gamma.abnormal COMMAND isp_eval_test_gamma abnormal)
