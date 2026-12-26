if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_test_qa
    test_qa.c
    qa_expected.c
    qa_util.c
    qa_filechain.c
    qa_chain.c
    qa_e2e.c
)
target_include_directories(isp_eval_test_qa PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(isp_eval_test_qa PRIVATE isp_eval_io)
if(TARGET isp_eval_3dnr)
    target_link_libraries(isp_eval_test_qa PRIVATE isp_eval_3dnr)
    target_compile_definitions(isp_eval_test_qa PRIVATE QA_HAVE_3DNR=1)
endif()
if(TARGET isp_eval_hdrwdr)
    target_link_libraries(isp_eval_test_qa PRIVATE isp_eval_hdrwdr)
    target_compile_definitions(isp_eval_test_qa PRIVATE QA_HAVE_HDRWDR=1)
endif()
if(TARGET isp_eval_alsc)
    target_link_libraries(isp_eval_test_qa PRIVATE isp_eval_alsc)
    target_compile_definitions(isp_eval_test_qa PRIVATE QA_HAVE_ALSC=1)
endif()
if(TARGET isp_eval_ccm)
    target_link_libraries(isp_eval_test_qa PRIVATE isp_eval_ccm)
    target_compile_definitions(isp_eval_test_qa PRIVATE QA_HAVE_CCM=1)
endif()
if(TARGET isp_eval_demosaic)
    target_link_libraries(isp_eval_test_qa PRIVATE isp_eval_demosaic)
    target_compile_definitions(isp_eval_test_qa PRIVATE QA_HAVE_DEMOSAIC=1)
endif()
if(TARGET isp_eval_synth)
    add_dependencies(isp_eval_test_qa isp_eval_synth)
endif()
isp_eval_enable_warnings(isp_eval_test_qa)

file(TO_CMAKE_PATH "${CMAKE_CURRENT_BINARY_DIR}" QA_BIN_FWD)

add_test(NAME qa.expected_table COMMAND isp_eval_test_qa --mode table)
set_tests_properties(qa.expected_table PROPERTIES WORKING_DIRECTORY "${QA_BIN_FWD}")

add_test(NAME qa.file_interface
    COMMAND isp_eval_test_qa --mode file-interface --synth $<TARGET_FILE:isp_eval_synth>
            --work "${QA_BIN_FWD}/file_iface")
set_tests_properties(qa.file_interface PROPERTIES WORKING_DIRECTORY "${QA_BIN_FWD}" TIMEOUT 120)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/file_iface_other/elsewhere")
add_test(NAME qa.file_interface_other_cwd
    COMMAND isp_eval_test_qa --mode file-interface --synth $<TARGET_FILE:isp_eval_synth>
            --work "${QA_BIN_FWD}/file_iface_other")
set_tests_properties(qa.file_interface_other_cwd PROPERTIES
    WORKING_DIRECTORY "${QA_BIN_FWD}/file_iface_other/elsewhere"
    TIMEOUT 120)

foreach(group 3dnr hdrwdr alsc ccm demosaic)
    add_test(NAME qa.chain.${group}
        COMMAND isp_eval_test_qa --mode chain --module ${group} --synth $<TARGET_FILE:isp_eval_synth>
                --work "${QA_BIN_FWD}/chain_${group}")
    set_tests_properties(qa.chain.${group} PROPERTIES
        WORKING_DIRECTORY "${QA_BIN_FWD}"
        TIMEOUT 120
        SKIP_RETURN_CODE 77)
endforeach()

set(QA_E2E_CASES
    synthetic_3dnr
    synthetic_3dnr_ghost
    synthetic_3dnr_nochange
    synthetic_hdr
    synthetic_hdr_sidefx
    synthetic_hdr_nochange
    synthetic_wdr
    synthetic_wdr_halo
    synthetic_wdr_nochange
    synthetic_alsc
    synthetic_alsc_overcorr
    synthetic_alsc_overcorr_saturated
    synthetic_alsc_nochange
    synthetic_ccm
    synthetic_ccm_neutral_cast
    synthetic_ccm_nochange
    synthetic_demosaic
    synthetic_demosaic_blur
    synthetic_demosaic_nochange
    neg_3dnr_switch_unconfirmed
    neg_3dnr_missing_guard
    neg_3dnr_missing_primary
    neg_3dnr_sequence_out_of_range
    neg_3dnr_ab_matrix_mismatch
    neg_3dnr_roi_out_of_bounds
    neg_3dnr_missing_media
    neg_3dnr_truncated_media
    neg_ccm_missing_reference
    neg_ccm_invalid_reference
    neg_ccm_missing_ref_media
    neg_demosaic_missing_reference
    neg_crop_frame_out_of_range
)
list(LENGTH QA_E2E_CASES QA_E2E_COUNT)

if(TARGET isp_eval)
    message(STATUS "QA: isp_eval CLI target present; enabling ${QA_E2E_COUNT} E2E CLI tests")
    add_test(NAME qa.e2e.setup
        COMMAND isp_eval_test_qa --mode generate --synth $<TARGET_FILE:isp_eval_synth>
                --work "${QA_BIN_FWD}/e2e_work")
    set_tests_properties(qa.e2e.setup PROPERTIES
        WORKING_DIRECTORY "${QA_BIN_FWD}"
        FIXTURES_SETUP qa_e2e_samples
        TIMEOUT 120)
    foreach(case_name IN LISTS QA_E2E_CASES)
        add_test(NAME qa.e2e.${case_name}
            COMMAND isp_eval_test_qa --mode e2e-case --name ${case_name}
                    --cli $<TARGET_FILE:isp_eval>
                    --samples "${QA_BIN_FWD}/e2e_work/samples"
                    --work "${QA_BIN_FWD}/e2e_work")
        set_tests_properties(qa.e2e.${case_name} PROPERTIES
            WORKING_DIRECTORY "${QA_BIN_FWD}"
            FIXTURES_REQUIRED qa_e2e_samples
            TIMEOUT 120)
    endforeach()
else()
    message(STATUS "QA: isp_eval CLI target NOT present; registering ${QA_E2E_COUNT} E2E tests as UNRUN/SKIPPED (not executed, not passed):")
    set(QA_UNRUN_LIST "")
    foreach(case_name IN LISTS QA_E2E_CASES)
        add_test(NAME qa.e2e.${case_name}
            COMMAND isp_eval_test_qa --mode e2e-case --name ${case_name})
        set_tests_properties(qa.e2e.${case_name} PROPERTIES
            WORKING_DIRECTORY "${QA_BIN_FWD}"
            SKIP_RETURN_CODE 77)
        list(APPEND QA_UNRUN_LIST "qa.e2e.${case_name}")
    endforeach()
    message(STATUS "QA unrun E2E tests: ${QA_UNRUN_LIST}")
endif()

# Optional v0.2 independent QA detail suite directory (auto-enabled when present).
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/../qa_detail/CMakeLists.txt")
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../qa_detail" "${CMAKE_CURRENT_BINARY_DIR}/qa_detail")
endif()
