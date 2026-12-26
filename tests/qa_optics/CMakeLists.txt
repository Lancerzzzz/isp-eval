if(NOT BUILD_TESTING)
    return()
endif()

# Independent v0.3 optics-module file-level CLI acceptance suite.
add_executable(isp_eval_test_qa_optics
    test_qa_optics.c
    qa_optics_expected.c
    qa_optics_util.c
    qa_optics_features.c
    qa_optics_report.c
    qa_optics_suite.c
    "${CMAKE_CURRENT_SOURCE_DIR}/../qa/qa_util.c"
)
target_include_directories(isp_eval_test_qa_optics PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../qa"
)
target_link_libraries(isp_eval_test_qa_optics PRIVATE isp_eval_io isp_eval_core)
if(TARGET isp_eval)
    add_dependencies(isp_eval_test_qa_optics isp_eval)
endif()
if(TARGET isp_eval_synth_optics)
    add_dependencies(isp_eval_test_qa_optics isp_eval_synth_optics)
endif()
isp_eval_enable_warnings(isp_eval_test_qa_optics)

file(TO_CMAKE_PATH "${CMAKE_CURRENT_BINARY_DIR}" QA_OPTICS_BIN_FWD)

add_test(NAME qa_optics.expected_table COMMAND isp_eval_test_qa_optics --mode table)
set_tests_properties(qa_optics.expected_table PROPERTIES WORKING_DIRECTORY "${QA_OPTICS_BIN_FWD}")

set(QA_OPTICS_CLI_OK 0)
set(QA_OPTICS_CLI_PATH "NONE")
if(TARGET isp_eval AND TARGET isp_eval_io AND TARGET isp_eval_report)
    set(QA_OPTICS_CLI_OK 1)
    set(QA_OPTICS_CLI_PATH "$<TARGET_FILE:isp_eval>")
endif()
set(QA_OPTICS_GEN_OK 0)
set(QA_OPTICS_GEN_PATH "NONE")
if(TARGET isp_eval_synth_optics)
    set(QA_OPTICS_GEN_OK 1)
    set(QA_OPTICS_GEN_PATH "$<TARGET_FILE:isp_eval_synth_optics>")
endif()

set(QA_OPTICS_MODULES obc lsc crosstalk false_color pfc)
set(QA_OPTICS_UNRUN "")
foreach(module IN LISTS QA_OPTICS_MODULES)
    set(QA_OPTICS_MOD_OK 0)
    if(TARGET isp_eval_${module})
        set(QA_OPTICS_MOD_OK 1)
    endif()
    if(QA_OPTICS_GEN_OK AND QA_OPTICS_MOD_OK AND QA_OPTICS_CLI_OK)
        message(STATUS "QA optics ${module}: enabled (generator + module + CLI/report/io targets present)")
    else()
        message(STATUS "QA optics ${module}: UNRUN (generator=${QA_OPTICS_GEN_OK} module=${QA_OPTICS_MOD_OK} cli/report/io=${QA_OPTICS_CLI_OK})")
        list(APPEND QA_OPTICS_UNRUN "qa_optics.${module}")
    endif()
    add_test(NAME qa_optics.${module}
        COMMAND isp_eval_test_qa_optics --mode module --module ${module}
                --work "${QA_OPTICS_BIN_FWD}/work_${module}"
                --cli "${QA_OPTICS_CLI_PATH}"
                --synth-optics "${QA_OPTICS_GEN_PATH}"
                --module-present ${QA_OPTICS_MOD_OK}
                --generator-present ${QA_OPTICS_GEN_OK}
                --cli-present ${QA_OPTICS_CLI_OK})
    set_tests_properties(qa_optics.${module} PROPERTIES
        WORKING_DIRECTORY "${QA_OPTICS_BIN_FWD}"
        TIMEOUT 180
        SKIP_RETURN_CODE 77)
endforeach()

if(QA_OPTICS_UNRUN)
    message(STATUS "QA optics unrun module tests (explicit UNRUN, not passed): ${QA_OPTICS_UNRUN}")
else()
    message(STATUS "QA optics: full build detected; all 5 module CLI suites enabled (16 normal cases + 29 negative runs)")
endif()
