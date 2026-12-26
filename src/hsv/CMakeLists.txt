add_library(isp_eval_hsv STATIC
    hsv.c
    hsv_color.c
)

target_link_libraries(isp_eval_hsv PUBLIC isp_eval_core)
isp_eval_enable_warnings(isp_eval_hsv)
