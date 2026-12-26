add_library(isp_eval_false_color STATIC false_color.c)

target_link_libraries(isp_eval_false_color PUBLIC isp_eval_core)
if(UNIX)
    target_link_libraries(isp_eval_false_color PUBLIC m)
endif()
isp_eval_enable_warnings(isp_eval_false_color)
