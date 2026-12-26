add_library(isp_eval_color_transform STATIC color_transform.c)

target_link_libraries(isp_eval_color_transform PUBLIC isp_eval_core)
if(UNIX)
    target_link_libraries(isp_eval_color_transform PUBLIC m)
endif()
isp_eval_enable_warnings(isp_eval_color_transform)
