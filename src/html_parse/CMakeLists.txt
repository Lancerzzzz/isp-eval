add_library(isp_eval_html_parse STATIC
    html_parse.c
)

target_link_libraries(isp_eval_html_parse PUBLIC isp_eval_html_report)
isp_eval_enable_warnings(isp_eval_html_parse)
