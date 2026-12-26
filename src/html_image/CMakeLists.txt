add_library(isp_eval_html_image STATIC
    html_image.c
)

target_link_libraries(isp_eval_html_image PUBLIC isp_eval_html_report)
isp_eval_enable_warnings(isp_eval_html_image)
