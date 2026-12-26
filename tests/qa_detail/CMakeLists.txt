if(NOT BUILD_TESTING)
    return()
endif()

# Independent v0.2 detail-module CLI acceptance suite.
# It reuses only read-only QA helper utilities from ../qa and never modifies
# existing QA assertions, samples, product code or the top-level build.
add_executable(isp_eval_test_qa_detail
    test_qa_detail.c
    qa_detail_expected.c
    qa_detail_util.c
    qa_detail_features.c
    qa_detail_report.c
    qa_detail_suite.c
    "${CMAKE_CURRENT_SOURCE_DIR}/../qa/qa_util.c"
)
target_include_directories(isp_eval_test_qa_detail PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../qa"
)
target_link_libraries(isp_eval_test_qa_detail PRIVATE isp_eval_io isp_eval_core)
if(TARGET isp_eval)
    add_dependencies(isp_eval_test_qa_detail isp_eval)
endif()
if(TARGET isp_eval_synth_detail)
    add_dependencies(isp_eval_test_qa_detail isp_eval_synth_detail)
endif()
isp_eval_enable_warnings(isp_eval_test_qa_detail)

file(TO_CMAKE_PATH "${CMAKE_CURRENT_BINARY_DIR}" QA_DETAIL_BIN_FWD)

add_test(NAME qa_detail.expected_table COMMAND isp_eval_test_qa_detail --mode table)
set_tests_properties(qa_detail.expected_table PROPERTIES WORKING_DIRECTORY "${QA_DETAIL_BIN_FWD}")

set(QA_DETAIL_CLI_OK 0)
set(QA_DETAIL_CLI_PATH "NONE")
if(TARGET isp_eval AND TARGET isp_eval_io AND TARGET isp_eval_report)
    set(QA_DETAIL_CLI_OK 1)
    set(QA_DETAIL_CLI_PATH "$<TARGET_FILE:isp_eval>")
endif()

set(QA_DETAIL_GEN_OK 0)
set(QA_DETAIL_GEN_PATH "NONE")
if(TARGET isp_eval_synth_detail)
    set(QA_DETAIL_GEN_OK 1)
    set(QA_DETAIL_GEN_PATH "$<TARGET_FILE:isp_eval_synth_detail>")
endif()

set(QA_DETAIL_MODULES luma_nr chroma_nr sharpness dpc despike)
set(QA_DETAIL_UNRUN "")
foreach(module IN LISTS QA_DETAIL_MODULES)
    set(QA_DETAIL_MOD_OK 0)
    if(TARGET isp_eval_${module})
        set(QA_DETAIL_MOD_OK 1)
    endif()
    if(QA_DETAIL_GEN_OK AND QA_DETAIL_MOD_OK AND QA_DETAIL_CLI_OK)
        message(STATUS "QA detail ${module}: enabled (generator + module + CLI/report/io targets present)")
    else()
        message(STATUS "QA detail ${module}: UNRUN (generator=${QA_DETAIL_GEN_OK} module=${QA_DETAIL_MOD_OK} cli/report/io=${QA_DETAIL_CLI_OK})")
        list(APPEND QA_DETAIL_UNRUN "qa_detail.${module}")
    endif()
    add_test(NAME qa_detail.${module}
        COMMAND isp_eval_test_qa_detail --mode module --module ${module}
                --work "${QA_DETAIL_BIN_FWD}/work_${module}"
                --cli "${QA_DETAIL_CLI_PATH}"
                --synth-detail "${QA_DETAIL_GEN_PATH}"
                --module-present ${QA_DETAIL_MOD_OK}
                --generator-present ${QA_DETAIL_GEN_OK}
                --cli-present ${QA_DETAIL_CLI_OK})
    set_tests_properties(qa_detail.${module} PROPERTIES
        WORKING_DIRECTORY "${QA_DETAIL_BIN_FWD}"
        TIMEOUT 180
        SKIP_RETURN_CODE 77)
endforeach()

if(QA_DETAIL_UNRUN)
    message(STATUS "QA detail unrun module tests (explicit UNRUN, not passed): ${QA_DETAIL_UNRUN}")
else()
    message(STATUS "QA detail: full build detected; all 5 module CLI suites enabled (15 normal cases + 25 negative runs)")
endif()
