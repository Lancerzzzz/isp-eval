if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_pfc test_pfc.c)
target_link_libraries(isp_eval_test_pfc PRIVATE isp_eval_pfc isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_pfc)

add_test(NAME pfc.analysis COMMAND isp_eval_test_pfc)
