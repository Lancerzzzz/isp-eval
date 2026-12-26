add_library(isp_eval_obc STATIC obc.c)

target_link_libraries(isp_eval_obc PUBLIC isp_eval_core)
isp_eval_enable_warnings(isp_eval_obc)
