if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_lsc test_lsc.c)
target_link_libraries(isp_eval_test_lsc PRIVATE isp_eval_lsc isp_eval_alsc isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_lsc)

add_test(NAME lsc.positive COMMAND isp_eval_test_lsc positive)
add_test(NAME lsc.guards COMMAND isp_eval_test_lsc guards)
add_test(NAME lsc.stride COMMAND isp_eval_test_lsc stride)
add_test(NAME lsc.abnormal COMMAND isp_eval_test_lsc abnormal)
