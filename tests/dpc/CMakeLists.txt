if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_dpc test_dpc.c)
target_link_libraries(isp_eval_test_dpc PRIVATE isp_eval_dpc isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_dpc)

add_test(NAME dpc.analysis COMMAND isp_eval_test_dpc)
