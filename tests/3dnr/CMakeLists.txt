if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_3dnr test_3dnr.c)
target_link_libraries(isp_eval_test_3dnr PRIVATE isp_eval_3dnr isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_3dnr)

add_test(NAME 3dnr.analysis COMMAND isp_eval_test_3dnr)
