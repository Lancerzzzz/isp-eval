if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_hdrwdr_hdr test_hdr.c)
target_link_libraries(isp_eval_test_hdrwdr_hdr PRIVATE isp_eval_hdrwdr isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_hdrwdr_hdr)
add_test(NAME hdrwdr.hdr COMMAND isp_eval_test_hdrwdr_hdr)

add_executable(isp_eval_test_hdrwdr_wdr test_wdr.c)
target_link_libraries(isp_eval_test_hdrwdr_wdr PRIVATE isp_eval_hdrwdr isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_hdrwdr_wdr)
add_test(NAME hdrwdr.wdr COMMAND isp_eval_test_hdrwdr_wdr)
