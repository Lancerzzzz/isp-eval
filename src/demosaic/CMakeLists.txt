add_library(isp_eval_demosaic STATIC
    demosaic.c
)

target_link_libraries(isp_eval_demosaic PUBLIC isp_eval_core)
isp_eval_enable_warnings(isp_eval_demosaic)
