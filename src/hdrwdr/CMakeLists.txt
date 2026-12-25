add_library(isp_eval_hdrwdr STATIC
    hdrwdr_common.c
    hdr.c
    wdr.c
)

target_link_libraries(isp_eval_hdrwdr PUBLIC isp_eval_core)
isp_eval_enable_warnings(isp_eval_hdrwdr)
