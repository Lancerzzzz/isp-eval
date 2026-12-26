add_library(isp_eval_dpc STATIC dpc.c)

target_link_libraries(isp_eval_dpc PUBLIC isp_eval_core)
if(UNIX)
    target_link_libraries(isp_eval_dpc PUBLIC m)
endif()
isp_eval_enable_warnings(isp_eval_dpc)
