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
