#ifndef ISP_EVAL_TRACE_IO_INTERNAL_H
#define ISP_EVAL_TRACE_IO_INTERNAL_H

#include "isp_eval/trace.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define TRACE_IO_MANIFEST_LINE_MAX 2048u
#define TRACE_IO_CSV_LINE_MAX 16384u

typedef struct trace_io_log_diag {
    bool has_invalid;
    bool has_unverified;
    char invalid_reason[ISP_EVAL_REASON_MAX];
    char unverified_reason[ISP_EVAL_REASON_MAX];
} trace_io_log_diag;

typedef struct trace_io_owned {
    isp_eval_trace_document document;
    isp_eval_trace_frame *frames;
    uint32_t *frame_lines;
    size_t frames_capacity;
    char manifest_abs[ISP_EVAL_PATH_MAX];
    char manifest_dir[ISP_EVAL_PATH_MAX];
    char frames_csv_abs[ISP_EVAL_PATH_MAX];
    trace_io_log_diag diag;
} trace_io_owned;

typedef struct trace_io_checks {
    isp_eval_trace_format_outcome log_format;
    char log_format_reason[ISP_EVAL_REASON_MAX];
    bool alignment_ok;
    char alignment_reason[ISP_EVAL_REASON_MAX];
    bool reference_ok;
    char reference_reason[ISP_EVAL_REASON_MAX];
    bool values_ok;
    char values_reason[ISP_EVAL_REASON_MAX];
    bool hardware_fields_ok;
    char hardware_fields_reason[ISP_EVAL_REASON_MAX];
    isp_eval_trace_hw_outcome hardware_audit;
    char hardware_audit_reason[ISP_EVAL_REASON_MAX];
} trace_io_checks;

typedef isp_eval_status (*isp_eval_trace_eval_fn)(const isp_eval_trace_document *document,
                                                  isp_eval_trace_result *out, isp_eval_error *err);

/* ------------------------------------------------------------------------- */
/* trace_util.c: diagnostics, strict scalars, text, paths, bounded line I/O  */
/* ------------------------------------------------------------------------- */

void trace_io_format(char *dst, size_t cap, const char *fmt, ...);
isp_eval_status trace_io_fail(isp_eval_error *err, isp_eval_status status, const char *fmt, ...);
isp_eval_status trace_io_fail_line(isp_eval_error *err, isp_eval_status status, uint32_t line, const char *fmt,
                                   ...);

void trace_io_diag_invalid(trace_io_log_diag *diag, uint32_t line, const char *fmt, ...);
void trace_io_diag_unverified(trace_io_log_diag *diag, uint32_t line, const char *fmt, ...);

bool trace_io_parse_u32(const char *text, uint32_t *out);
bool trace_io_parse_u64(const char *text, uint64_t *out);
bool trace_io_parse_decimal(const char *text, double *out);
bool trace_io_config_compatible(const char *a, const char *b);

void trace_io_copy_text(char *dst, size_t cap, const char *src);
size_t trace_io_trim_left(char **text);
void trace_io_trim(char **text);

bool trace_io_path_canonicalize(const char *path, char *out, size_t cap, isp_eval_error *err);
bool trace_io_paths_equal(const char *a, const char *b);
/* 1 for a directory, 0 for another object, -1 if stat fails. */
int trace_io_stat_is_dir(const char *path);

typedef struct trace_io_line_reader {
    FILE *fp;
    unsigned char pending[3];
    int pending_len;
    int pending_pos;
    bool bom_checked;
    uint32_t line_no;
    char *buf;
    size_t cap;
    size_t max_len;
} trace_io_line_reader;

typedef enum trace_io_line_result {
    TRACE_IO_LINE_EOF = 0,
    TRACE_IO_LINE_OK = 1,
    TRACE_IO_LINE_ERROR = -1
} trace_io_line_result;

bool trace_io_line_reader_init(trace_io_line_reader *reader, FILE *fp, size_t max_len);
void trace_io_line_reader_free(trace_io_line_reader *reader);
trace_io_line_result trace_io_line_reader_next(trace_io_line_reader *reader, char *detail, size_t detail_cap);

/* ------------------------------------------------------------------------- */
/* trace_manifest.c / trace_csv.c                                            */
/* ------------------------------------------------------------------------- */

isp_eval_status trace_io_load_manifest(const char *manifest_path, trace_io_owned *owned, isp_eval_error *err);
isp_eval_status trace_io_load_csv(trace_io_owned *owned, isp_eval_error *err);
void trace_io_owned_free(trace_io_owned *owned);

/* ------------------------------------------------------------------------- */
/* trace_checks.c: alignment / reference / values / execution-evidence audit */
/* ------------------------------------------------------------------------- */

void trace_io_compute_checks(const trace_io_owned *owned, trace_io_checks *checks);
void trace_io_finalize_result(const trace_io_owned *owned, const isp_eval_trace_module_info *info,
                              const trace_io_checks *checks, isp_eval_trace_result *result);

/* ------------------------------------------------------------------------- */
/* trace_dispatch.c: optional target dispatch table                          */
/* ------------------------------------------------------------------------- */

isp_eval_trace_eval_fn trace_io_find_evaluator(isp_eval_trace_module module, const char **target_name_out);

/* ------------------------------------------------------------------------- */
/* trace_report.c                                                            */
/* ------------------------------------------------------------------------- */

isp_eval_status trace_io_write_report(const trace_io_owned *owned, const isp_eval_trace_result *result,
                                      const char *out_dir, isp_eval_error *err);

#endif /* ISP_EVAL_TRACE_IO_INTERNAL_H */
