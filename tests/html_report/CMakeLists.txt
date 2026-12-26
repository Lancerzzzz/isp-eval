if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_html_report test_html_report.c)
target_link_libraries(isp_eval_test_html_report PRIVATE isp_eval_html_report isp_eval_core)
file(TO_CMAKE_PATH "${CMAKE_CURRENT_BINARY_DIR}" ISP_EVAL_HTML_REPORT_TEST_BINDIR)
target_compile_definitions(isp_eval_test_html_report PRIVATE
    ISP_EVAL_HTML_REPORT_TEST_BINDIR="${ISP_EVAL_HTML_REPORT_TEST_BINDIR}"
)
isp_eval_enable_warnings(isp_eval_test_html_report)

foreach(topic image trace escape assets output model layout)
    add_test(NAME html_report.${topic} COMMAND isp_eval_test_html_report ${topic})
    set_tests_properties(html_report.${topic} PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
endforeach()
