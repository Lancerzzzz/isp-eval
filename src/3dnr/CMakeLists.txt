add_library(isp_eval_3dnr STATIC 3dnr.c)

target_link_libraries(isp_eval_3dnr PUBLIC isp_eval_core)
if(UNIX)
    target_link_libraries(isp_eval_3dnr PUBLIC m)
endif()
isp_eval_enable_warnings(isp_eval_3dnr)
