add_library(isp_eval_report STATIC
    report.c
)

target_link_libraries(isp_eval_report PUBLIC isp_eval_core)
if(TARGET isp_eval_io)
    target_link_libraries(isp_eval_report PUBLIC isp_eval_io)
endif()
isp_eval_enable_warnings(isp_eval_report)
