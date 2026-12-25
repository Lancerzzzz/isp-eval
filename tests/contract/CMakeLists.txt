if(NOT BUILD_TESTING)
    return()
endif()

add_executable(isp_eval_contract_test test_contract.c)
target_link_libraries(isp_eval_contract_test PRIVATE isp_eval_core)
isp_eval_enable_warnings(isp_eval_contract_test)

add_test(NAME contract_core COMMAND isp_eval_contract_test)
