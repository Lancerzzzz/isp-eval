if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_io_manifest_test test_manifest.c)
target_link_libraries(isp_eval_io_manifest_test PRIVATE isp_eval_io)
isp_eval_enable_warnings(isp_eval_io_manifest_test)

add_executable(isp_eval_io_source_test test_source.c)
target_link_libraries(isp_eval_io_source_test PRIVATE isp_eval_io)
isp_eval_enable_warnings(isp_eval_io_source_test)

add_executable(isp_eval_io_pair_test test_pair.c)
target_link_libraries(isp_eval_io_pair_test PRIVATE isp_eval_io)
isp_eval_enable_warnings(isp_eval_io_pair_test)

file(MAKE_DIRECTORY
    "${CMAKE_CURRENT_BINARY_DIR}/manifest_tmp/media"
    "${CMAKE_CURRENT_BINARY_DIR}/manifest_tmp/sub"
    "${CMAKE_CURRENT_BINARY_DIR}/source_tmp/media"
    "${CMAKE_CURRENT_BINARY_DIR}/pair_tmp/media"
    "${CMAKE_CURRENT_BINARY_DIR}/pair_tmp/elsewhere"
)

file(TO_CMAKE_PATH "${CMAKE_CURRENT_BINARY_DIR}/manifest_tmp" IO_MANIFEST_TMP)
file(TO_CMAKE_PATH "${CMAKE_CURRENT_BINARY_DIR}/source_tmp" IO_SOURCE_TMP)
file(TO_CMAKE_PATH "${CMAKE_CURRENT_BINARY_DIR}/pair_tmp" IO_PAIR_TMP)

target_compile_definitions(isp_eval_io_manifest_test PRIVATE "ISP_EVAL_IO_MANIFEST_TMP=\"${IO_MANIFEST_TMP}\"")
target_compile_definitions(isp_eval_io_source_test PRIVATE "ISP_EVAL_IO_SOURCE_TMP=\"${IO_SOURCE_TMP}\"")
target_compile_definitions(isp_eval_io_pair_test PRIVATE "ISP_EVAL_IO_PAIR_TMP=\"${IO_PAIR_TMP}\"")

add_test(NAME io.manifest COMMAND isp_eval_io_manifest_test)
add_test(NAME io.source COMMAND isp_eval_io_source_test)
add_test(NAME io.pair COMMAND isp_eval_io_pair_test)
add_test(NAME io.pair_from_other_cwd COMMAND isp_eval_io_pair_test --from-other-cwd)
set_tests_properties(io.pair_from_other_cwd PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/pair_tmp/elsewhere")

if(UNIX AND NOT WIN32)
    add_executable(isp_eval_io_posix_links_test test_posix_manifest_links.c)
    target_link_libraries(isp_eval_io_posix_links_test PRIVATE isp_eval_io)
    isp_eval_enable_warnings(isp_eval_io_posix_links_test)
    add_test(NAME io.posix_manifest_links COMMAND isp_eval_io_posix_links_test)
endif()
