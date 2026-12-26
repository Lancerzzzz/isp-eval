# Trace parser/dispatch/report stream (target: isp_eval_trace_io).
# Pure C11, own directory only. Optional trace family target availability is
# detected at configure time (same pattern as the image CLI module table):
# missing families compile honest "unavailable" dispatch entries and never
# produce a report or a fake success.

set(ISP_EVAL_TRACE_IO_SOURCES
    trace_util.c
    trace_manifest.c
    trace_csv.c
    trace_checks.c
    trace_dispatch.c
    trace_report.c
    trace_io.c
)

add_library(isp_eval_trace_io STATIC ${ISP_EVAL_TRACE_IO_SOURCES})
target_link_libraries(isp_eval_trace_io PUBLIC isp_eval_core)
target_include_directories(isp_eval_trace_io PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
isp_eval_enable_warnings(isp_eval_trace_io)

if(NOT DEFINED ISP_EVAL_TRACE_STREAMS)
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
endif()

set(ISP_EVAL_TRACE_IO_AVAIL_DEFS)
set(ISP_EVAL_TRACE_IO_MODULE_LIBS)
foreach(trace_stream IN LISTS ISP_EVAL_TRACE_STREAMS)
    string(TOUPPER "${trace_stream}" trace_upper)
    if(TARGET isp_eval_trace_${trace_stream})
        list(APPEND ISP_EVAL_TRACE_IO_AVAIL_DEFS "ISP_EVAL_TRACE_IO_HAVE_${trace_upper}=1")
        list(APPEND ISP_EVAL_TRACE_IO_MODULE_LIBS "isp_eval_trace_${trace_stream}")
    else()
        list(APPEND ISP_EVAL_TRACE_IO_AVAIL_DEFS "ISP_EVAL_TRACE_IO_HAVE_${trace_upper}=0")
    endif()
endforeach()
target_compile_definitions(isp_eval_trace_io PRIVATE ${ISP_EVAL_TRACE_IO_AVAIL_DEFS})
if(ISP_EVAL_TRACE_IO_MODULE_LIBS)
    target_link_libraries(isp_eval_trace_io PUBLIC ${ISP_EVAL_TRACE_IO_MODULE_LIBS})
endif()
