add_library(isp_eval_ccm STATIC
    ccm.c
    color.c
)

target_link_libraries(isp_eval_ccm PUBLIC isp_eval_core)
isp_eval_enable_warnings(isp_eval_ccm)
