if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_contract_test test_contract.c)
target_link_libraries(isp_eval_contract_test PRIVATE isp_eval_core)
isp_eval_enable_warnings(isp_eval_contract_test)

add_test(NAME contract_core COMMAND isp_eval_contract_test)

add_executable(isp_eval_contract_next_test test_next_contract.c)
target_link_libraries(isp_eval_contract_next_test PRIVATE isp_eval_core)
if(TARGET isp_eval_io)
    target_link_libraries(isp_eval_contract_next_test PRIVATE isp_eval_io)
    target_compile_definitions(isp_eval_contract_next_test PRIVATE ISP_EVAL_TEST_HAVE_IO=1)
endif()
foreach(next_module luma_nr chroma_nr sharpness dpc despike)
    string(TOUPPER "${next_module}" next_module_upper)
    if(TARGET isp_eval_${next_module})
        target_link_libraries(isp_eval_contract_next_test PRIVATE isp_eval_${next_module})
        target_compile_definitions(isp_eval_contract_next_test PRIVATE
            "ISP_EVAL_TEST_HAVE_${next_module_upper}=1")
    endif()
endforeach()
isp_eval_enable_warnings(isp_eval_contract_next_test)

add_test(NAME contract_next_modules COMMAND isp_eval_contract_next_test)
