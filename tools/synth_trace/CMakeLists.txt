add_executable(isp_eval_synth_trace
    main.c
    synth_trace_cases.c
    synth_trace_render.c
)

target_include_directories(isp_eval_synth_trace PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")

if(COMMAND isp_eval_enable_warnings)
    isp_eval_enable_warnings(isp_eval_synth_trace)
elseif(MSVC)
    target_compile_options(isp_eval_synth_trace PRIVATE /W4)
else()
    target_compile_options(isp_eval_synth_trace PRIVATE -Wall -Wextra -Wpedantic)
endif()
