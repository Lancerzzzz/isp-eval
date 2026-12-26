add_library(isp_eval_color_to_gray STATIC color_to_gray.c)

target_link_libraries(isp_eval_color_to_gray PUBLIC isp_eval_core)
if(UNIX)
    target_link_libraries(isp_eval_color_to_gray PUBLIC m)
endif()
isp_eval_enable_warnings(isp_eval_color_to_gray)
