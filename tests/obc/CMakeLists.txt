if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_obc test_obc.c)
target_link_libraries(isp_eval_test_obc PRIVATE isp_eval_obc isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_obc)

add_test(NAME obc.positive COMMAND isp_eval_test_obc positive)
add_test(NAME obc.guards COMMAND isp_eval_test_obc guards)
add_test(NAME obc.stride COMMAND isp_eval_test_obc stride)
add_test(NAME obc.abnormal COMMAND isp_eval_test_obc abnormal)
