/*
 * Optional trace family target dispatch.
 *
 * Availability is wired at CMake configure time from the optional
 * src/trace_<token> targets (same pattern as the image CLI module table).
 * No evaluator symbols are referenced unless the corresponding target exists,
 * so a partial build links cleanly and honestly reports a missing library.
 */
#include "trace_io_internal.h"

#ifndef ISP_EVAL_TRACE_IO_HAVE_RGBIR
#define ISP_EVAL_TRACE_IO_HAVE_RGBIR 0
#endif
#ifndef ISP_EVAL_TRACE_IO_HAVE_AE_STATS
#define ISP_EVAL_TRACE_IO_HAVE_AE_STATS 0
#endif
#ifndef ISP_EVAL_TRACE_IO_HAVE_AE_CONTROL
#define ISP_EVAL_TRACE_IO_HAVE_AE_CONTROL 0
#endif
#ifndef ISP_EVAL_TRACE_IO_HAVE_AE_FLICKER
#define ISP_EVAL_TRACE_IO_HAVE_AE_FLICKER 0
#endif
#ifndef ISP_EVAL_TRACE_IO_HAVE_AE_POLICY
#define ISP_EVAL_TRACE_IO_HAVE_AE_POLICY 0
#endif
#ifndef ISP_EVAL_TRACE_IO_HAVE_AWB_STATS
#define ISP_EVAL_TRACE_IO_HAVE_AWB_STATS 0
#endif
#ifndef ISP_EVAL_TRACE_IO_HAVE_AWB_CONTROL
#define ISP_EVAL_TRACE_IO_HAVE_AWB_CONTROL 0
#endif
#ifndef ISP_EVAL_TRACE_IO_HAVE_AF_QUERY
#define ISP_EVAL_TRACE_IO_HAVE_AF_QUERY 0
#endif
#ifndef ISP_EVAL_TRACE_IO_HAVE_AF_WINDOW
#define ISP_EVAL_TRACE_IO_HAVE_AF_WINDOW 0
#endif
#ifndef ISP_EVAL_TRACE_IO_HAVE_AF_SEARCH
#define ISP_EVAL_TRACE_IO_HAVE_AF_SEARCH 0
#endif
#ifndef ISP_EVAL_TRACE_IO_HAVE_INIT_GAIN
#define ISP_EVAL_TRACE_IO_HAVE_INIT_GAIN 0
#endif
#ifndef ISP_EVAL_TRACE_IO_HAVE_BYPASS
#define ISP_EVAL_TRACE_IO_HAVE_BYPASS 0
#endif
#ifndef ISP_EVAL_TRACE_IO_HAVE_IQ_LOAD
#define ISP_EVAL_TRACE_IO_HAVE_IQ_LOAD 0
#endif
#ifndef ISP_EVAL_TRACE_IO_HAVE_DUMMY
#define ISP_EVAL_TRACE_IO_HAVE_DUMMY 0
#endif
#ifndef ISP_EVAL_TRACE_IO_HAVE_DAY_NIGHT
#define ISP_EVAL_TRACE_IO_HAVE_DAY_NIGHT 0
#endif

static isp_eval_trace_eval_fn lookup_function(isp_eval_trace_module module)
{
    switch (module) {
    case ISP_EVAL_TRACE_MODULE_RGBIR:
#if ISP_EVAL_TRACE_IO_HAVE_RGBIR
        return isp_eval_trace_eval_rgbir;
#else
        return NULL;
#endif
    case ISP_EVAL_TRACE_MODULE_AE_STATS:
#if ISP_EVAL_TRACE_IO_HAVE_AE_STATS
        return isp_eval_trace_eval_ae_stats;
#else
        return NULL;
#endif
    case ISP_EVAL_TRACE_MODULE_AE_CONTROL:
#if ISP_EVAL_TRACE_IO_HAVE_AE_CONTROL
        return isp_eval_trace_eval_ae_control;
#else
        return NULL;
#endif
    case ISP_EVAL_TRACE_MODULE_AE_FLICKER:
#if ISP_EVAL_TRACE_IO_HAVE_AE_FLICKER
        return isp_eval_trace_eval_ae_flicker;
#else
        return NULL;
#endif
    case ISP_EVAL_TRACE_MODULE_AE_POLICY:
#if ISP_EVAL_TRACE_IO_HAVE_AE_POLICY
        return isp_eval_trace_eval_ae_policy;
#else
        return NULL;
#endif
    case ISP_EVAL_TRACE_MODULE_AWB_STATS:
#if ISP_EVAL_TRACE_IO_HAVE_AWB_STATS
        return isp_eval_trace_eval_awb_stats;
#else
        return NULL;
#endif
    case ISP_EVAL_TRACE_MODULE_AWB_CONTROL:
#if ISP_EVAL_TRACE_IO_HAVE_AWB_CONTROL
        return isp_eval_trace_eval_awb_control;
#else
        return NULL;
#endif
    case ISP_EVAL_TRACE_MODULE_AF_QUERY:
#if ISP_EVAL_TRACE_IO_HAVE_AF_QUERY
        return isp_eval_trace_eval_af_query;
#else
        return NULL;
#endif
    case ISP_EVAL_TRACE_MODULE_AF_WINDOW:
#if ISP_EVAL_TRACE_IO_HAVE_AF_WINDOW
        return isp_eval_trace_eval_af_window;
#else
        return NULL;
#endif
    case ISP_EVAL_TRACE_MODULE_AF_SEARCH:
#if ISP_EVAL_TRACE_IO_HAVE_AF_SEARCH
        return isp_eval_trace_eval_af_search;
#else
        return NULL;
#endif
    case ISP_EVAL_TRACE_MODULE_INIT_GAIN:
#if ISP_EVAL_TRACE_IO_HAVE_INIT_GAIN
        return isp_eval_trace_eval_init_gain;
#else
        return NULL;
#endif
    case ISP_EVAL_TRACE_MODULE_BYPASS:
#if ISP_EVAL_TRACE_IO_HAVE_BYPASS
        return isp_eval_trace_eval_bypass;
#else
        return NULL;
#endif
    case ISP_EVAL_TRACE_MODULE_IQ_LOAD:
#if ISP_EVAL_TRACE_IO_HAVE_IQ_LOAD
        return isp_eval_trace_eval_iq_load;
#else
        return NULL;
#endif
    case ISP_EVAL_TRACE_MODULE_DUMMY:
#if ISP_EVAL_TRACE_IO_HAVE_DUMMY
        return isp_eval_trace_eval_dummy;
#else
        return NULL;
#endif
    case ISP_EVAL_TRACE_MODULE_DAY_NIGHT:
#if ISP_EVAL_TRACE_IO_HAVE_DAY_NIGHT
        return isp_eval_trace_eval_day_night;
#else
        return NULL;
#endif
    default:
        return NULL;
    }
}

isp_eval_trace_eval_fn trace_io_find_evaluator(isp_eval_trace_module module, const char **target_name_out)
{
    const isp_eval_trace_module_info *info = isp_eval_trace_module_find(module);

    if (target_name_out != NULL) {
        *target_name_out = info != NULL ? info->target_name : "isp_eval_trace_unknown";
    }
    if (info == NULL) {
        return NULL;
    }
    return lookup_function(module);
}
