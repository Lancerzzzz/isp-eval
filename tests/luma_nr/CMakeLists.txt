if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_luma_nr test_luma_nr.c)
target_link_libraries(isp_eval_test_luma_nr PRIVATE isp_eval_luma_nr isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_luma_nr)

add_test(NAME luma_nr.analysis COMMAND isp_eval_test_luma_nr)
