if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_crosstalk test_crosstalk.c)
target_link_libraries(isp_eval_test_crosstalk PRIVATE isp_eval_crosstalk isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_crosstalk)

add_test(NAME crosstalk.analysis COMMAND isp_eval_test_crosstalk)
