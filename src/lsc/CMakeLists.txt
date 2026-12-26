add_library(isp_eval_lsc STATIC lsc.c)

if(NOT TARGET isp_eval_alsc)
    message(FATAL_ERROR "isp_eval_lsc requires target isp_eval_alsc (add src/alsc before src/lsc)")
endif()

target_link_libraries(isp_eval_lsc PUBLIC isp_eval_core isp_eval_alsc)
isp_eval_enable_warnings(isp_eval_lsc)
