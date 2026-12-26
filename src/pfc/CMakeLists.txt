add_library(isp_eval_pfc STATIC pfc.c)

target_link_libraries(isp_eval_pfc PUBLIC isp_eval_core)
if(UNIX)
    target_link_libraries(isp_eval_pfc PUBLIC m)
endif()
isp_eval_enable_warnings(isp_eval_pfc)
