add_library(isp_eval_io STATIC
    io_util.c
    manifest.c
    file_source.c
)

target_link_libraries(isp_eval_io PUBLIC isp_eval_core)
isp_eval_enable_warnings(isp_eval_io)
