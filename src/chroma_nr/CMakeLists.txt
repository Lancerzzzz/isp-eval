add_library(isp_eval_chroma_nr STATIC chroma_nr.c)

target_link_libraries(isp_eval_chroma_nr PUBLIC isp_eval_core)
if(UNIX)
    target_link_libraries(isp_eval_chroma_nr PUBLIC m)
endif()
isp_eval_enable_warnings(isp_eval_chroma_nr)
