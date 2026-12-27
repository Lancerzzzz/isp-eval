cmake_minimum_required(VERSION 3.16)
project(isp_eval VERSION 0.8.1 LANGUAGES C)

#
# isp-eval - lightweight file-based ISP A/B evaluation suite
#
# Top-level build file (owned by W1). Streams W2-W10 must NOT edit this file:
# create your own directory's CMakeLists.txt from the list below and it will
# be picked up automatically.
#

include(CTest)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

# MinGW runtime is linked statically so test/report binaries have no extra
# DLL runtime dependency.
if(MINGW)
    add_link_options(-static)
endif()

# W1-owned helper available to every subdirectory.
function(isp_eval_enable_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
    endif()
endfunction()

# Module stream table (single registration point shared with src/cli). Optional
# next-batch directories absent on this branch are simply skipped, so all
# already-implemented modules remain usable.
set(ISP_EVAL_MODULE_STREAMS
    3dnr
    hdrwdr
    alsc
    ccm
    demosaic
    luma_nr
    chroma_nr
    sharpness
    dpc
    despike
    obc
    lsc
    crosstalk
    false_color
    pfc
    color_to_gray
    hsv
    saturation
    contrast_brightness
    gamma
    adaptive_gamma
    color_transform
    dehaze
    temperature_compensation
    false_color_chart
    luma_nr_multiframe
    chroma_nr_multiframe
)

# Device/log trace streams (independent `trace` subcommand; optional dirs).
# These are NOT image schema-1 modules and do not alter ISP_EVAL_MODULE_STREAMS.
set(ISP_EVAL_TRACE_STREAMS
    rgbir
    ae_stats
    ae_control
    ae_flicker
    ae_policy
    awb_stats
    awb_control
    af_query
    af_window
    af_search
    init_gain
    bypass
    iq_load
    dummy
    day_night
)

# Frozen stream directory layout. Only directories that already contain a
# CMakeLists.txt are added, so unfinished streams do not break the build.
set(ISP_EVAL_SUBDIRS
    src/core
    src/io
)
foreach(module_stream IN LISTS ISP_EVAL_MODULE_STREAMS)
    list(APPEND ISP_EVAL_SUBDIRS "src/${module_stream}")
endforeach()
foreach(trace_stream IN LISTS ISP_EVAL_TRACE_STREAMS)
    list(APPEND ISP_EVAL_SUBDIRS "src/trace_${trace_stream}")
endforeach()
list(APPEND ISP_EVAL_SUBDIRS
    src/trace_io
    src/report
    src/html_report
    src/html_parse
    src/html_image
    src/cli
    tools/synth
    tools/synth_detail
    tools/synth_optics
    tools/synth_render
    tools/synth_trace
    tools/synth_p0
    tests/contract
    tests/cli
    tests/io
)
foreach(module_stream IN LISTS ISP_EVAL_MODULE_STREAMS)
    list(APPEND ISP_EVAL_SUBDIRS "tests/${module_stream}")
endforeach()
foreach(trace_stream IN LISTS ISP_EVAL_TRACE_STREAMS)
    list(APPEND ISP_EVAL_SUBDIRS "tests/trace_${trace_stream}")
endforeach()
list(APPEND ISP_EVAL_SUBDIRS
    tests/trace_io
    tests/report
    tests/html_report
    tests/html_parse
    tests/html_image
    tests/html_qa
    tests/synth
    tests/synth_detail
    tests/synth_optics
    tests/synth_render
    tests/synth_trace
    tests/synth_p0
    tests/qa
    tests/qa_optics
    tests/qa_render
    tests/qa_trace
)

foreach(sub IN LISTS ISP_EVAL_SUBDIRS)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${sub}/CMakeLists.txt")
        if(NOT BUILD_TESTING AND sub MATCHES "^tests/")
            continue()
        endif()
        add_subdirectory("${sub}")
    endif()
endforeach()
