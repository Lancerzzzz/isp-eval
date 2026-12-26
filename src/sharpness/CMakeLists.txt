add_library(isp_eval_sharpness STATIC sharpness.c)

target_link_libraries(isp_eval_sharpness PUBLIC isp_eval_core)
if(UNIX)
    target_link_libraries(isp_eval_sharpness PUBLIC m)
endif()
isp_eval_enable_warnings(isp_eval_sharpness)
