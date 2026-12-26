if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_html_image test_html_image.c)
target_link_libraries(isp_eval_test_html_image PRIVATE isp_eval_html_image isp_eval_html_report isp_eval_core)
file(TO_CMAKE_PATH "${CMAKE_CURRENT_BINARY_DIR}" ISP_EVAL_HTML_IMAGE_TEST_BINDIR)
target_compile_definitions(isp_eval_test_html_image PRIVATE
    ISP_EVAL_HTML_IMAGE_TEST_BINDIR="${ISP_EVAL_HTML_IMAGE_TEST_BINDIR}"
)
isp_eval_enable_warnings(isp_eval_test_html_image)

foreach(topic pixels boundaries corrupt missing paths limits api)
    add_test(NAME html_image.${topic} COMMAND isp_eval_test_html_image ${topic})
    set_tests_properties(html_image.${topic} PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
endforeach()
