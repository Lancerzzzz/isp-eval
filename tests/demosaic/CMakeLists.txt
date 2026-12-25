if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_demosaic test_demosaic.c)
target_link_libraries(isp_eval_test_demosaic PRIVATE isp_eval_demosaic isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_demosaic)

add_test(NAME demosaic.eval COMMAND isp_eval_test_demosaic)
