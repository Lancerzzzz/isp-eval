if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_dehaze test_dehaze.c)
target_link_libraries(isp_eval_test_dehaze PRIVATE isp_eval_dehaze isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_dehaze)

add_test(NAME dehaze.positive COMMAND isp_eval_test_dehaze positive)
add_test(NAME dehaze.counter COMMAND isp_eval_test_dehaze counter)
add_test(NAME dehaze.cost COMMAND isp_eval_test_dehaze cost)
add_test(NAME dehaze.reference COMMAND isp_eval_test_dehaze reference)
add_test(NAME dehaze.stride COMMAND isp_eval_test_dehaze stride)
add_test(NAME dehaze.abnormal COMMAND isp_eval_test_dehaze abnormal)
