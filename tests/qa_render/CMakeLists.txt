if(NOT BUILD_TESTING)
    return()
endif()

# Independent v0.4 target-reference render QA suite.
# It links only public core/io libraries and reuses read-only generic helpers
# from ../qa/qa_util.c; it never modifies product code, old QA or top-level CMake.
add_executable(isp_eval_test_qa_render
    test_qa_render.c
    qa_render_expected.c
    qa_render_util.c
    qa_render_features.c
    qa_render_report.c
    qa_render_suite.c
    "${CMAKE_CURRENT_SOURCE_DIR}/../qa/qa_util.c"
)
target_include_directories(isp_eval_test_qa_render PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/../qa"
)
target_link_libraries(isp_eval_test_qa_render PRIVATE isp_eval_io isp_eval_core)
if(TARGET isp_eval)
    add_dependencies(isp_eval_test_qa_render isp_eval)
endif()
if(TARGET isp_eval_synth_render)
    add_dependencies(isp_eval_test_qa_render isp_eval_synth_render)
endif()
isp_eval_enable_warnings(isp_eval_test_qa_render)

file(TO_CMAKE_PATH "${CMAKE_CURRENT_BINARY_DIR}" QA_RENDER_BIN_FWD)

add_test(NAME qa_render.expected_table COMMAND isp_eval_test_qa_render --mode table)
set_tests_properties(qa_render.expected_table PROPERTIES WORKING_DIRECTORY "${QA_RENDER_BIN_FWD}")

set(QA_RENDER_CLI_OK 0)
set(QA_RENDER_CLI_PATH "NONE")
if(TARGET isp_eval AND TARGET isp_eval_io AND TARGET isp_eval_report)
    set(QA_RENDER_CLI_OK 1)
    set(QA_RENDER_CLI_PATH "$<TARGET_FILE:isp_eval>")
endif()
set(QA_RENDER_GEN_OK 0)
set(QA_RENDER_GEN_PATH "NONE")
if(TARGET isp_eval_synth_render)
    set(QA_RENDER_GEN_OK 1)
    set(QA_RENDER_GEN_PATH "$<TARGET_FILE:isp_eval_synth_render>")
endif()

set(QA_RENDER_MODULES
    color_to_gray
    hsv
    saturation
    contrast_brightness
    gamma
    adaptive_gamma
    color_transform
    dehaze
    temperature_compensation
)
set(QA_RENDER_UNRUN "")
foreach(module IN LISTS QA_RENDER_MODULES)
    set(QA_RENDER_MOD_OK 0)
    if(TARGET isp_eval_${module})
        set(QA_RENDER_MOD_OK 1)
    endif()
    if(QA_RENDER_GEN_OK AND QA_RENDER_MOD_OK AND QA_RENDER_CLI_OK)
        message(STATUS "QA render ${module}: enabled (generator + module + CLI/report/io targets present)")
    else()
        message(STATUS "QA render ${module}: UNRUN/SKIPPED (generator=${QA_RENDER_GEN_OK} module=${QA_RENDER_MOD_OK} cli/report/io=${QA_RENDER_CLI_OK}); not executed, not passed")
        list(APPEND QA_RENDER_UNRUN "qa_render.${module}")
    endif()
    add_test(NAME qa_render.${module}
        COMMAND isp_eval_test_qa_render --mode module --module ${module}
                --work "${QA_RENDER_BIN_FWD}/work_${module}"
                --cli "${QA_RENDER_CLI_PATH}"
                --synth-render "${QA_RENDER_GEN_PATH}"
                --module-present ${QA_RENDER_MOD_OK}
                --generator-present ${QA_RENDER_GEN_OK}
                --cli-present ${QA_RENDER_CLI_OK})
    set_tests_properties(qa_render.${module} PROPERTIES
        WORKING_DIRECTORY "${QA_RENDER_BIN_FWD}"
        TIMEOUT 300
        SKIP_RETURN_CODE 77)
endforeach()

if(QA_RENDER_UNRUN)
    message(STATUS "QA render UNRUN/SKIPPED module tests (explicit skip, not passed): ${QA_RENDER_UNRUN}")
else()
    message(STATUS "QA render: full build detected; all 9 module CLI suites enabled (27 normal cases + 94 negative runs)")
endif()
