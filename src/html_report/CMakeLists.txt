add_library(isp_eval_html_report STATIC
    html_model.c
    html_style.c
    html_render.c
)

target_link_libraries(isp_eval_html_report PUBLIC isp_eval_core)
isp_eval_enable_warnings(isp_eval_html_report)
