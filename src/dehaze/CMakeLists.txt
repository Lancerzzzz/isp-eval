add_library(isp_eval_dehaze STATIC dehaze.c)

target_link_libraries(isp_eval_dehaze PUBLIC isp_eval_core)
isp_eval_enable_warnings(isp_eval_dehaze)
