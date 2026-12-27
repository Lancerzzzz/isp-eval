add_library(isp_eval_core STATIC
    types.c
    error.c
    frame.c
    roi.c
    metric.c
    source.c
    pair.c
    p0.c
    analysis.c
    target_ref.c
    trace.c
)

target_include_directories(isp_eval_core PUBLIC "${PROJECT_SOURCE_DIR}/include")
isp_eval_enable_warnings(isp_eval_core)
