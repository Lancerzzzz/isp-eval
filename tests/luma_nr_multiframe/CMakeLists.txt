if(NOT TARGET isp_eval_luma_nr_multiframe)
    return()
endif()
add_executable(isp_eval_test_luma_nr_multiframe test_luma_nr_multiframe.c)
target_link_libraries(isp_eval_test_luma_nr_multiframe PRIVATE isp_eval_luma_nr_multiframe)
isp_eval_enable_warnings(isp_eval_test_luma_nr_multiframe)
add_test(NAME luma_nr_multiframe.analysis COMMAND isp_eval_test_luma_nr_multiframe)

if(TARGET isp_eval AND TARGET isp_eval_report AND TARGET isp_eval_html_report AND TARGET isp_eval_io)
    add_test(NAME luma_nr_multiframe.cli COMMAND "${CMAKE_COMMAND}"
        "-DCLI=$<TARGET_FILE:isp_eval>" "-DFIXTURE=$<TARGET_FILE:isp_eval_test_luma_nr_multiframe>"
        "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/cli" -P "${CMAKE_CURRENT_SOURCE_DIR}/run_report.cmake")
endif()
