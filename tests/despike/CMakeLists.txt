if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_despike test_despike.c)
target_link_libraries(isp_eval_test_despike PRIVATE isp_eval_despike isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_despike)

add_test(NAME despike.analysis COMMAND isp_eval_test_despike)
