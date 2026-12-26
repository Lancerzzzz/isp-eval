if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_html_parse test_html_parse.c)
target_link_libraries(isp_eval_test_html_parse PRIVATE isp_eval_html_parse isp_eval_html_report isp_eval_core)
file(TO_CMAKE_PATH "${CMAKE_CURRENT_BINARY_DIR}" ISP_EVAL_HTML_PARSE_TEST_BINDIR)
target_compile_definitions(isp_eval_test_html_parse PRIVATE
    ISP_EVAL_HTML_PARSE_TEST_BINDIR="${ISP_EVAL_HTML_PARSE_TEST_BINDIR}"
)
isp_eval_enable_warnings(isp_eval_test_html_parse)

foreach(topic image trace csv utf8 negative limits errors)
    add_test(NAME html_parse.${topic} COMMAND isp_eval_test_html_parse ${topic})
    set_tests_properties(html_parse.${topic} PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
endforeach()
