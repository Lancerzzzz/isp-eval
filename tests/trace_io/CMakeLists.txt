if(NOT BUILD_TESTING)
    return()
endif()

# Test-only library built from the same product sources with isolated fake
# evaluators (fake_modules.c) and all 15 availability macros set. The fake
# sources are never linked into isp_eval_trace_io, the CLI, or any product
# target; the real product target is exercised by
# isp_eval_trace_io_missing_test below.
set(ISP_EVAL_TRACE_IO_TEST_SRC_DIR "${PROJECT_SOURCE_DIR}/src/trace_io")
add_library(isp_eval_trace_io_testlib STATIC
    "${ISP_EVAL_TRACE_IO_TEST_SRC_DIR}/trace_util.c"
    "${ISP_EVAL_TRACE_IO_TEST_SRC_DIR}/trace_manifest.c"
    "${ISP_EVAL_TRACE_IO_TEST_SRC_DIR}/trace_csv.c"
    "${ISP_EVAL_TRACE_IO_TEST_SRC_DIR}/trace_checks.c"
    "${ISP_EVAL_TRACE_IO_TEST_SRC_DIR}/trace_dispatch.c"
    "${ISP_EVAL_TRACE_IO_TEST_SRC_DIR}/trace_report.c"
    "${ISP_EVAL_TRACE_IO_TEST_SRC_DIR}/trace_io.c"
    fake_modules.c
)
target_include_directories(isp_eval_trace_io_testlib PRIVATE
    "${ISP_EVAL_TRACE_IO_TEST_SRC_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}"
)
target_link_libraries(isp_eval_trace_io_testlib PUBLIC isp_eval_core)
if(NOT DEFINED ISP_EVAL_TRACE_STREAMS)
    set(ISP_EVAL_TRACE_STREAMS
        rgbir
        ae_stats
        ae_control
        ae_flicker
        ae_policy
        awb_stats
        awb_control
        af_query
        af_window
        af_search
        init_gain
        bypass
        iq_load
        dummy
        day_night
    )
endif()
foreach(trace_stream IN LISTS ISP_EVAL_TRACE_STREAMS)
    string(TOUPPER "${trace_stream}" trace_upper)
    target_compile_definitions(isp_eval_trace_io_testlib PRIVATE
        "ISP_EVAL_TRACE_IO_HAVE_${trace_upper}=1"
    )
endforeach()
isp_eval_enable_warnings(isp_eval_trace_io_testlib)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/tmp")
file(TO_CMAKE_PATH "${CMAKE_CURRENT_BINARY_DIR}/tmp" ISP_EVAL_TRACE_IO_TEST_TMP_DIR)

add_executable(isp_eval_trace_io_test test_trace_io.c test_util.c)
target_link_libraries(isp_eval_trace_io_test PRIVATE isp_eval_trace_io_testlib)
target_compile_definitions(isp_eval_trace_io_test PRIVATE
    "ISP_EVAL_TRACE_IO_TEST_TMP=\"${ISP_EVAL_TRACE_IO_TEST_TMP_DIR}\""
)
isp_eval_enable_warnings(isp_eval_trace_io_test)

foreach(topic
    manifest_valid
    manifest_errors
    manifest_paths
    csv_errors
    csv_semantics
    missing_alignment
    hardware_audit
    report_format
    output_guards
    io_errors
    dispatch_all
    reference_names
    extrema_bounds
)
    add_test(NAME trace_io.${topic} COMMAND isp_eval_trace_io_test ${topic})
endforeach()

# The missing-dependency assertions apply to a partial build with no trace
# family libraries linked into the product target (this branch). Once family
# targets are merged/integrated, availability is no longer "missing", so these
# two tests are skipped instead of asserting an outdated partial-build state.
set(ISP_EVAL_TRACE_IO_ANY_FAMILY_TARGET FALSE)
foreach(trace_stream IN LISTS ISP_EVAL_TRACE_STREAMS)
    if(TARGET isp_eval_trace_${trace_stream})
        set(ISP_EVAL_TRACE_IO_ANY_FAMILY_TARGET TRUE)
    endif()
endforeach()

if(NOT ISP_EVAL_TRACE_IO_ANY_FAMILY_TARGET)
    add_executable(isp_eval_trace_io_missing_test test_missing_dependency.c test_util.c)
    target_link_libraries(isp_eval_trace_io_missing_test PRIVATE isp_eval_trace_io)
    target_compile_definitions(isp_eval_trace_io_missing_test PRIVATE
        "ISP_EVAL_TRACE_IO_TEST_TMP=\"${ISP_EVAL_TRACE_IO_TEST_TMP_DIR}\""
    )
    isp_eval_enable_warnings(isp_eval_trace_io_missing_test)
    add_test(NAME trace_io.missing_dependency COMMAND isp_eval_trace_io_missing_test)

    if(TARGET isp_eval)
        add_executable(isp_eval_trace_io_cli_missing_test test_cli_missing_module.c test_util.c)
        target_compile_definitions(isp_eval_trace_io_cli_missing_test PRIVATE
            "ISP_EVAL_TRACE_IO_TEST_TMP=\"${ISP_EVAL_TRACE_IO_TEST_TMP_DIR}\""
        )
        isp_eval_enable_warnings(isp_eval_trace_io_cli_missing_test)
        add_test(NAME trace_io.cli_missing_module
                 COMMAND isp_eval_trace_io_cli_missing_test $<TARGET_FILE:isp_eval>)
    endif()
else()
    set(ISP_EVAL_TRACE_IO_ALL_FAMILIES TRUE)
    foreach(trace_stream IN LISTS ISP_EVAL_TRACE_STREAMS)
        if(NOT TARGET isp_eval_trace_${trace_stream})
            set(ISP_EVAL_TRACE_IO_ALL_FAMILIES FALSE)
        endif()
    endforeach()
    if(TARGET isp_eval AND TARGET isp_eval_synth_trace AND ISP_EVAL_TRACE_IO_ALL_FAMILIES)
        file(TO_CMAKE_PATH "${PROJECT_SOURCE_DIR}/docs" ISP_EVAL_TRACE_IO_DOCS_DIR_CMAKE)
        add_executable(isp_eval_trace_io_cli_integration_test test_cli_integration.c test_util.c)
        target_compile_definitions(isp_eval_trace_io_cli_integration_test PRIVATE
            "ISP_EVAL_TRACE_IO_TEST_TMP=\"${ISP_EVAL_TRACE_IO_TEST_TMP_DIR}\""
            "ISP_EVAL_TRACE_IO_DOCS_DIR=\"${ISP_EVAL_TRACE_IO_DOCS_DIR_CMAKE}\""
        )
        isp_eval_enable_warnings(isp_eval_trace_io_cli_integration_test)
        add_test(NAME trace_io.cli_integration
                 COMMAND isp_eval_trace_io_cli_integration_test
                         $<TARGET_FILE:isp_eval>
                         $<TARGET_FILE:isp_eval_synth_trace>)
    endif()
endif()
