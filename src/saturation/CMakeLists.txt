add_library(isp_eval_saturation STATIC
    saturation.c
    sat_color.c
)

target_link_libraries(isp_eval_saturation PUBLIC isp_eval_core)
isp_eval_enable_warnings(isp_eval_saturation)
