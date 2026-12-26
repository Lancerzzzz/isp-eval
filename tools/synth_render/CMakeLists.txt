add_executable(isp_eval_synth_render
    main.c
    synth_render_cases.c
    synth_render_render.c
)

target_include_directories(isp_eval_synth_render PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")

if(COMMAND isp_eval_enable_warnings)
    isp_eval_enable_warnings(isp_eval_synth_render)
elseif(MSVC)
    target_compile_options(isp_eval_synth_render PRIVATE /W4)
else()
    target_compile_options(isp_eval_synth_render PRIVATE -Wall -Wextra -Wpedantic)
endif()
