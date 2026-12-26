add_library(isp_eval_crosstalk STATIC crosstalk.c)

target_link_libraries(isp_eval_crosstalk PUBLIC isp_eval_core)
if(UNIX)
    target_link_libraries(isp_eval_crosstalk PUBLIC m)
endif()
isp_eval_enable_warnings(isp_eval_crosstalk)
