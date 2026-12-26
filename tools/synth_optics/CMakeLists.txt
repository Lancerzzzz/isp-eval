add_executable(isp_eval_synth_optics
    main.c
    synth_optics_cases.c
    synth_optics_render.c
)

target_include_directories(isp_eval_synth_optics PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")

if(COMMAND isp_eval_enable_warnings)
    isp_eval_enable_warnings(isp_eval_synth_optics)
elseif(MSVC)
    target_compile_options(isp_eval_synth_optics PRIVATE /W4)
else()
    target_compile_options(isp_eval_synth_optics PRIVATE -Wall -Wextra -Wpedantic)
endif()
