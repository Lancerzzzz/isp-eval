if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_alsc test_alsc.c)
target_link_libraries(isp_eval_test_alsc PRIVATE isp_eval_alsc isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_alsc)

add_test(NAME alsc.positive COMMAND isp_eval_test_alsc positive)
add_test(NAME alsc.guards COMMAND isp_eval_test_alsc guards)
add_test(NAME alsc.chroma_stride COMMAND isp_eval_test_alsc chroma_stride)
add_test(NAME alsc.abnormal COMMAND isp_eval_test_alsc abnormal)
