add_executable(isp_eval_synth
    main.c
    synth_cases.c
    synth_render.c
)

target_include_directories(isp_eval_synth PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
isp_eval_enable_warnings(isp_eval_synth)
