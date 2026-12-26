if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_chroma_nr test_chroma_nr.c)
target_link_libraries(isp_eval_test_chroma_nr PRIVATE isp_eval_chroma_nr isp_eval_core)
isp_eval_enable_warnings(isp_eval_test_chroma_nr)

add_test(NAME chroma_nr.analysis COMMAND isp_eval_test_chroma_nr)
