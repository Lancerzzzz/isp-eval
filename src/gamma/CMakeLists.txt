add_library(isp_eval_gamma STATIC gamma.c)

target_link_libraries(isp_eval_gamma PUBLIC isp_eval_core)
isp_eval_enable_warnings(isp_eval_gamma)
