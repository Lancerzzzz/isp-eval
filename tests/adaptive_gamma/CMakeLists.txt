if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_adaptive_gamma test_adaptive_gamma.c)
target_link_libraries(isp_eval_test_adaptive_gamma PRIVATE isp_eval_adaptive_gamma isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_adaptive_gamma)

add_test(NAME adaptive_gamma.analysis COMMAND isp_eval_test_adaptive_gamma)
