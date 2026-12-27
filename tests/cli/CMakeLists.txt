if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_cli_args test_cli_args.c)
target_link_libraries(isp_eval_test_cli_args PRIVATE isp_eval_cli_args)
isp_eval_enable_warnings(isp_eval_test_cli_args)
add_test(NAME cli.args COMMAND isp_eval_test_cli_args)

if(TARGET isp_eval)
    add_executable(isp_eval_test_cli_process test_cli_process.c)
    target_link_libraries(isp_eval_test_cli_process PRIVATE isp_eval_cli_args)
    isp_eval_enable_warnings(isp_eval_test_cli_process)
    add_test(NAME cli.process COMMAND isp_eval_test_cli_process $<TARGET_FILE:isp_eval>)

    add_executable(isp_eval_test_cli_trace_skeleton test_cli_trace_skeleton.c)
    isp_eval_enable_warnings(isp_eval_test_cli_trace_skeleton)
    add_test(NAME cli.trace_skeleton COMMAND isp_eval_test_cli_trace_skeleton $<TARGET_FILE:isp_eval>)

    add_executable(isp_eval_test_cli_report test_cli_report.c)
    target_link_libraries(isp_eval_test_cli_report PRIVATE isp_eval_cli_args)
    isp_eval_enable_warnings(isp_eval_test_cli_report)
    add_test(NAME cli.report COMMAND isp_eval_test_cli_report $<TARGET_FILE:isp_eval>)
endif()

if(TARGET isp_eval AND TARGET isp_eval_io AND TARGET isp_eval_report)
    add_executable(isp_eval_test_cli_next test_cli_next.c)
    isp_eval_enable_warnings(isp_eval_test_cli_next)
    add_test(NAME cli.next_modules COMMAND isp_eval_test_cli_next $<TARGET_FILE:isp_eval>)

    add_executable(isp_eval_test_cli_v03 test_cli_v03.c)
    isp_eval_enable_warnings(isp_eval_test_cli_v03)
    add_test(NAME cli.v03_modules COMMAND isp_eval_test_cli_v03 $<TARGET_FILE:isp_eval>)

    add_executable(isp_eval_test_cli_v04 test_cli_v04.c)
    isp_eval_enable_warnings(isp_eval_test_cli_v04)
    add_test(NAME cli.v04_modules COMMAND isp_eval_test_cli_v04 $<TARGET_FILE:isp_eval>)

    add_executable(isp_eval_test_cli_p0 test_cli_p0.c)
    target_link_libraries(isp_eval_test_cli_p0 PRIVATE isp_eval_io isp_eval_report)
    isp_eval_enable_warnings(isp_eval_test_cli_p0)
    set(p0_test_availability)
    foreach(p0_test_stream false_color luma_nr chroma_nr false_color_chart luma_nr_multiframe chroma_nr_multiframe)
        if(TARGET isp_eval_${p0_test_stream})
            list(APPEND p0_test_availability yes)
        else()
            list(APPEND p0_test_availability no)
        endif()
    endforeach()
    if(TARGET isp_eval_html_parse AND TARGET isp_eval_html_image AND TARGET isp_eval_html_report)
        target_compile_definitions(isp_eval_test_cli_p0 PRIVATE ISP_EVAL_TEST_HAVE_P0_HTML=1)
    endif()
    add_test(NAME cli.p0_modules COMMAND isp_eval_test_cli_p0 $<TARGET_FILE:isp_eval> ${p0_test_availability})
endif()

if(TARGET isp_eval AND TARGET isp_eval_core AND TARGET isp_eval_synth_render AND TARGET isp_eval_synth)
    add_executable(isp_eval_test_cli_v04_identity test_cli_v04_identity.c)
    target_link_libraries(isp_eval_test_cli_v04_identity PRIVATE isp_eval_core)
    isp_eval_enable_warnings(isp_eval_test_cli_v04_identity)
    add_dependencies(isp_eval_test_cli_v04_identity isp_eval isp_eval_synth_render isp_eval_synth)
    add_test(NAME cli.v04_identity
             COMMAND isp_eval_test_cli_v04_identity
                     $<TARGET_FILE:isp_eval>
                     $<TARGET_FILE:isp_eval_synth_render>
                     $<TARGET_FILE:isp_eval_synth>)
endif()
