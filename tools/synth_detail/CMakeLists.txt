add_executable(isp_eval_synth_detail
    main.c
    synth_detail_cases.c
    synth_detail_render.c
)

target_include_directories(isp_eval_synth_detail PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
isp_eval_enable_warnings(isp_eval_synth_detail)
