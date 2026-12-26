if(NOT BUILD_TESTING)
    return()
endif()

# Independent v0.5 trace/log CLI acceptance suite (tests/qa_trace only).
# It links only public core/io libraries and reuses read-only generic helpers
# from ../qa/qa_util.c; it never modifies product code, old tests or CMake.
add_executable(isp_eval_test_qa_trace
    test_qa_trace.c
    qa_trace_expected.c
    qa_trace_util.c
    qa_trace_model.c
    qa_trace_report.c
    qa_trace_suite.c
    "${CMAKE_CURRENT_SOURCE_DIR}/../qa/qa_util.c"
)
target_include_directories(isp_eval_test_qa_trace PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../qa"
)
target_link_libraries(isp_eval_test_qa_trace PRIVATE isp_eval_io isp_eval_core)
if(TARGET isp_eval)
    add_dependencies(isp_eval_test_qa_trace isp_eval)
endif()
if(TARGET isp_eval_synth_trace)
    add_dependencies(isp_eval_test_qa_trace isp_eval_synth_trace)
endif()
isp_eval_enable_warnings(isp_eval_test_qa_trace)

file(TO_CMAKE_PATH "${CMAKE_CURRENT_BINARY_DIR}" QA_TRACE_BIN_FWD)

# The frozen expectation table is always built and actually executed; it
# validates all 15 families, 45 synthetic cases, 32+14 required metrics and
# the 340-run negative plan against the public trace contract.
add_test(NAME qa_trace.expected_table COMMAND isp_eval_test_qa_trace --mode table)
set_tests_properties(qa_trace.expected_table PROPERTIES WORKING_DIRECTORY "${QA_TRACE_BIN_FWD}")

# Fallback stream list for standalone builds; top-level defines the same list.
if(NOT DEFINED ISP_EVAL_TRACE_STREAMS)
    set(ISP_EVAL_TRACE_STREAMS
        rgbir ae_stats ae_control ae_flicker ae_policy
        awb_stats awb_control af_query af_window af_search
        init_gain bypass iq_load dummy day_night
    )
endif()

set(QA_TRACE_CLI_OK 0)
set(QA_TRACE_CLI_PATH "NONE")
set(QA_TRACE_CLI_WHY "isp_eval/trace_io missing")
if(TARGET isp_eval AND TARGET isp_eval_trace_io)
    set(QA_TRACE_CLI_OK 1)
    set(QA_TRACE_CLI_PATH "$<TARGET_FILE:isp_eval>")
    set(QA_TRACE_CLI_WHY "present")
endif()
set(QA_TRACE_GEN_OK 0)
set(QA_TRACE_GEN_PATH "NONE")
if(TARGET isp_eval_synth_trace)
    set(QA_TRACE_GEN_OK 1)
    set(QA_TRACE_GEN_PATH "$<TARGET_FILE:isp_eval_synth_trace>")
endif()

set(QA_TRACE_ALL_MODULES_OK 1)
set(QA_TRACE_MISSING_MODULES "")
foreach(token IN LISTS ISP_EVAL_TRACE_STREAMS)
    if(NOT TARGET isp_eval_trace_${token})
        set(QA_TRACE_ALL_MODULES_OK 0)
        list(APPEND QA_TRACE_MISSING_MODULES ${token})
    endif()
endforeach()

set(QA_TRACE_UNRUN "")
foreach(token IN LISTS ISP_EVAL_TRACE_STREAMS)
    set(QA_TRACE_MOD_OK 0)
    if(TARGET isp_eval_trace_${token})
        set(QA_TRACE_MOD_OK 1)
    endif()
    if(QA_TRACE_CLI_OK AND QA_TRACE_GEN_OK AND QA_TRACE_ALL_MODULES_OK AND QA_TRACE_MOD_OK)
        message(STATUS "QA trace ${token}: enabled (generator + trace_io + CLI + all 15 module targets present)")
    else()
        message(STATUS "QA trace ${token}: UNRUN/SKIPPED (cli=${QA_TRACE_CLI_OK} trace_io=${QA_TRACE_CLI_OK} generator=${QA_TRACE_GEN_OK} all_modules=${QA_TRACE_ALL_MODULES_OK}); not executed, not passed")
        list(APPEND QA_TRACE_UNRUN "qa_trace.${token}")
    endif()
    add_test(NAME qa_trace.${token}
        COMMAND isp_eval_test_qa_trace --mode module --module ${token}
                --work "${QA_TRACE_BIN_FWD}/work_${token}"
                --cli "${QA_TRACE_CLI_PATH}"
                --synth-trace "${QA_TRACE_GEN_PATH}"
                --module-present ${QA_TRACE_MOD_OK}
                --generator-present ${QA_TRACE_GEN_OK}
                --cli-present ${QA_TRACE_CLI_OK}
                --all-modules-present ${QA_TRACE_ALL_MODULES_OK})
    set_tests_properties(qa_trace.${token} PROPERTIES
        WORKING_DIRECTORY "${QA_TRACE_BIN_FWD}"
        TIMEOUT 600
        SKIP_RETURN_CODE 77)
endforeach()

if(QA_TRACE_UNRUN)
    message(STATUS "QA trace UNRUN/SKIPPED family tests (explicit skip, not passed): ${QA_TRACE_UNRUN}; missing trace modules: ${QA_TRACE_MISSING_MODULES}")
else()
    message(STATUS "QA trace: full build detected; all 15 family CLI suites enabled (45 positive cases + 340 negative runs = 385 real CLI runs)")
endif()
