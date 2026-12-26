add_library(isp_eval_despike STATIC despike.c)

target_link_libraries(isp_eval_despike PUBLIC isp_eval_core)
if(UNIX)
    target_link_libraries(isp_eval_despike PUBLIC m)
endif()
isp_eval_enable_warnings(isp_eval_despike)
