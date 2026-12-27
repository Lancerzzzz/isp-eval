if(NOT BUILD_TESTING OR NOT TARGET isp_eval_synth_p0 OR NOT TARGET isp_eval_io)
    return()
endif()

add_executable(isp_eval_test_synth_p0 test_inputs.c)
target_link_libraries(isp_eval_test_synth_p0 PRIVATE isp_eval_io)
add_dependencies(isp_eval_test_synth_p0 isp_eval_synth_p0)
isp_eval_enable_warnings(isp_eval_test_synth_p0)

add_test(NAME synth_p0.frozen_examples
    COMMAND "${CMAKE_COMMAND}"
        "-DGENERATOR_EXE=$<TARGET_FILE:isp_eval_synth_p0>"
        "-DCHECK_EXE=$<TARGET_FILE:isp_eval_test_synth_p0>"
        "-DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/check_examples.cmake"
)
set_tests_properties(synth_p0.frozen_examples PROPERTIES TIMEOUT 60)

if(TARGET isp_eval AND TARGET isp_eval_report AND TARGET isp_eval_html_report
        AND TARGET isp_eval_html_parse AND TARGET isp_eval_html_image)
    set(p0_user_targets)
    foreach(module IN ITEMS false_color_chart luma_nr_multiframe chroma_nr_multiframe)
        if(TARGET isp_eval_${module})
            list(APPEND p0_user_targets "-DHAVE_${module}=ON")
        else()
            list(APPEND p0_user_targets "-DHAVE_${module}=OFF")
        endif()
    endforeach()
    add_test(NAME synth_p0.user_path
        COMMAND "${CMAKE_COMMAND}"
            "-DGENERATOR_EXE=$<TARGET_FILE:isp_eval_synth_p0>"
            "-DCLI=$<TARGET_FILE:isp_eval>"
            "-DTEST_DIR=${CMAKE_CURRENT_BINARY_DIR}"
            ${p0_user_targets}
            -P "${CMAKE_CURRENT_SOURCE_DIR}/user_path.cmake"
    )
    set_tests_properties(synth_p0.user_path PROPERTIES TIMEOUT 60)
endif()
