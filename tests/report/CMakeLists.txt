if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_report test_report.c)
target_link_libraries(isp_eval_test_report PRIVATE isp_eval_report isp_eval_core)

if(TARGET isp_eval_io)
    # W2 file source is merged: link the real implementation.
    target_link_libraries(isp_eval_test_report PRIVATE isp_eval_io)
else()
    # W2 isp_eval_io is not merged yet: test-scoped in-memory fake source,
    # never part of isp_eval_report or any production executable.
    add_library(isp_eval_report_test_fake_io STATIC fake_file_source.c)
    target_link_libraries(isp_eval_report_test_fake_io PUBLIC isp_eval_core)
    isp_eval_enable_warnings(isp_eval_report_test_fake_io)
    target_link_libraries(isp_eval_test_report PRIVATE isp_eval_report_test_fake_io)
endif()

file(TO_CMAKE_PATH "${CMAKE_CURRENT_BINARY_DIR}" ISP_EVAL_REPORT_TEST_BINDIR)
target_compile_definitions(isp_eval_test_report PRIVATE
    ISP_EVAL_REPORT_TEST_BINDIR="${ISP_EVAL_REPORT_TEST_BINDIR}"
)
isp_eval_enable_warnings(isp_eval_test_report)

foreach(topic summary evidence csv crops_nv12 crops_ppm crop_errors paths)
    add_test(NAME report.${topic} COMMAND isp_eval_test_report ${topic})
    set_tests_properties(report.${topic} PROPERTIES WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
endforeach()
