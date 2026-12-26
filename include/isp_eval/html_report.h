#ifndef ISP_EVAL_HTML_REPORT_H
#define ISP_EVAL_HTML_REPORT_H

/*
 * v0.6 offline visual report contract (single-file HTML presentation layer).
 *
 * Scope and boundaries:
 *   - Consumes ONLY an existing v0.5 report directory produced by `run` or
 *     `trace`: summary.txt, metrics.csv and the PPM crop files referenced by
 *     summary.txt's `crop:` lines under crops/. It never opens the manifest,
 *     original ISP output, reference media, trace CSV, logs or any unrelated
 *     file, never calls an ISP/SDK/evaluator and never recomputes metrics or
 *     changes verdicts. The v0.5 report contract and CLI behavior for
 *     `run`/`trace` are unchanged.
 *   - Output is one deterministic UTF-8 HTML file with inline CSS only:
 *     no JavaScript, no external links, no network requests (CSP meta
 *     restricts resources to inline style and data: images), no timestamps,
 *     no host/absolute paths and no unrelated raw files.
 *   - Pure C11 + standard C library only.
 *
 * Split of ownership:
 *   - Public header, top-level CMake, CLI dispatch and HTML presentation:
 *       include/isp_eval/html_report.h, src/html_report/, src/cli/,
 *       tests/html_report/, docs/html_report.md
 *   - Parser stream (src/html_parse/, target isp_eval_html_parse,
 *     tests/html_parse/): implements isp_eval_html_parse_directory().
 *   - Image-embedding stream (src/html_image/, target isp_eval_html_image,
 *     tests/html_image/): implements isp_eval_html_load_crop_images().
 *   - Independent QA stream (tests/html_qa/, docs/html_qa.md): end-to-end
 *     CLI/HTML/security/limit verification without editing production code.
 *
 * Model/helper ownership: all fixed-layout structs below are caller-owned
 * plain structs (no heap inside isp_eval_html_report). isp_eval_html_images
 * owns heap data URI strings and is released with isp_eval_html_images_free().
 */

#include "isp_eval/error.h"
#include "isp_eval/types.h"

#define ISP_EVAL_HTML_FORMAT_VERSION 1u

/* Model collection limits (match/inherit the frozen v0.5 report limits). */
#define ISP_EVAL_HTML_MAX_METRICS 16u
#define ISP_EVAL_HTML_MAX_CROPS 16u
#define ISP_EVAL_HTML_MAX_CROP_ERRORS 17u
#define ISP_EVAL_HTML_MAX_REFERENCES 8u

/* Fixed text buffer sizes used by the model below. */
#define ISP_EVAL_HTML_TEXT_MAX 512u
#define ISP_EVAL_HTML_LONG_TEXT_MAX 1024u
#define ISP_EVAL_HTML_VALUE_TEXT_MAX 48u
#define ISP_EVAL_HTML_REF_MAX 160u
#define ISP_EVAL_HTML_VERSION_TEXT_MAX 128u

/*
 * Resource limits (all streams must enforce these; callers may not assume
 * larger inputs are accepted). All sizes are in bytes except pixel counts.
 */
#define ISP_EVAL_HTML_MAX_SUMMARY_BYTES 262144u        /* summary.txt input */
#define ISP_EVAL_HTML_MAX_METRICS_CSV_BYTES 1048576u   /* metrics.csv input */
#define ISP_EVAL_HTML_MAX_IMAGE_PIXELS 4194304u        /* decoded pixels per crop image */
#define ISP_EVAL_HTML_MAX_IMAGE_DIMENSION 16384u       /* width or height per crop image */
#define ISP_EVAL_HTML_MAX_IMAGE_SOURCE_BYTES 12582912u /* PPM crop file bytes (12 MiB) */
#define ISP_EVAL_HTML_MAX_IMAGE_DATA_URI_BYTES 16777216u /* data URI per embedded image */
#define ISP_EVAL_HTML_MAX_TOTAL_IMAGE_BYTES 33554432u  /* sum of embedded data URIs */
#define ISP_EVAL_HTML_MAX_OUTPUT_BYTES 67108864u       /* rendered HTML output bytes */

typedef enum isp_eval_html_report_kind {
    ISP_EVAL_HTML_KIND_UNKNOWN = 0,
    ISP_EVAL_HTML_KIND_IMAGE_RUN = 1,
    ISP_EVAL_HTML_KIND_TRACE = 2
} isp_eval_html_report_kind;

/*
 * One metric row. Text values (a_value/b_value/delta) are copied verbatim from
 * the report (metrics.csv is authoritative for labels/reasons and RFC4180
 * fields) so the renderer never reformats or recomputes numbers. For an
 * invalid metric valid=false, a_value/b_value/delta are empty strings and
 * invalid_reason explains why; the renderer must not display them as zero.
 */
typedef struct isp_eval_html_metric {
    char id[ISP_EVAL_METRIC_ID_MAX];      /* 64 */
    char label[ISP_EVAL_LABEL_MAX];       /* 96 */
    char role[24];                        /* target | side_effect */
    char direction[24];                   /* higher_is_better | lower_is_better | none */
    char unit[ISP_EVAL_UNIT_MAX];         /* 32 */
    bool valid;
    char a_value[ISP_EVAL_HTML_VALUE_TEXT_MAX];
    char b_value[ISP_EVAL_HTML_VALUE_TEXT_MAX];
    char delta[ISP_EVAL_HTML_VALUE_TEXT_MAX];
    char invalid_reason[ISP_EVAL_REASON_MAX];
} isp_eval_html_metric;

/*
 * One successfully recorded `crop:` line from summary.txt. Each *_ref is the
 * report-relative reference exactly as written in summary.txt, and must be
 * of the frozen form "crops/<roi>_<off|on|ab|diff>.ppm" with a safe ROI name
 * (1..63 chars, [A-Za-z0-9_-]). The HTML renderer never prints these paths.
 */
typedef struct isp_eval_html_crop_entry {
    char roi[ISP_EVAL_NAME_MAX];
    char off_ref[ISP_EVAL_HTML_REF_MAX];
    char on_ref[ISP_EVAL_HTML_REF_MAX];
    char ab_ref[ISP_EVAL_HTML_REF_MAX];
    char diff_ref[ISP_EVAL_HTML_REF_MAX];
} isp_eval_html_crop_entry;

/*
 * One `crop_error:` line from summary.txt. roi is empty for a whole-report
 * error; reason holds the human-readable cause (for per-ROI errors it may
 * include the ROI name prefix if the parser cannot split it unambiguously).
 */
typedef struct isp_eval_html_crop_error {
    char roi[ISP_EVAL_NAME_MAX];
    char reason[ISP_EVAL_REASON_MAX];
} isp_eval_html_crop_error;

/*
 * One `reference:` line from a trace summary.txt. Values are kept as report
 * text (no reformatting). has_value/has_time_ms are false when the report
 * line says n/a.
 */
typedef struct isp_eval_html_reference {
    char name[ISP_EVAL_NAME_MAX];
    char kind[ISP_EVAL_NAME_MAX];
    char present[16];     /* yes | no | unknown */
    char valid[16];       /* yes | no | unknown */
    char independent[16]; /* yes | no | unknown */
    char source[ISP_EVAL_HTML_LONG_TEXT_MAX];
    bool has_value;
    char value[ISP_EVAL_HTML_VALUE_TEXT_MAX];
    char unit[ISP_EVAL_UNIT_MAX];
    bool has_time_ms;
    char time_ms[ISP_EVAL_HTML_VALUE_TEXT_MAX];
    char missing_reason[ISP_EVAL_REASON_MAX];
} isp_eval_html_reference;

/*
 * Parsed report model (kind selects image run fields or trace fields).
 * All fields are NUL-terminated fixed buffers; parser must fail with
 * ISP_EVAL_ERR_FORMAT rather than silently truncate an overlong field.
 *
 * Image run: case_id/module/scene/provenance/data_note/source_id/
 *   source_frames/exposure_group/arm_a_config/arm_b_config/switch_confirmed/
 *   evaluator_version/contract_version/verdict/verdict_reason/side_effect/
 *   side_effect_note/crop_frame_offset + metrics + crops + crop_errors.
 * Trace: case_id (= trace_id)/module/scene/provenance/data_note/trace_schema/
 *   trace_source/device/time_basis/sync_tolerance_ms/frame_count/event_count/
 *   reference_count_text/log_format(+reason)/controlled_ab(+reason)/
 *   hardware_evidence(+reason)/side_effect(+note)/missing_fields/
 *   frame_reference_missing + references + metrics (crops empty).
 */
typedef struct isp_eval_html_report {
    isp_eval_html_report_kind kind;

    /* Common header fields. */
    char case_id[ISP_EVAL_NAME_MAX];   /* image case_id; trace trace_id */
    char module[ISP_EVAL_NAME_MAX];
    char scene[ISP_EVAL_NAME_MAX];
    char provenance[ISP_EVAL_ID_MAX];  /* real_device | synthetic_selfcheck | other */
    char data_note[ISP_EVAL_HTML_TEXT_MAX];

    /* Image `run` fields. */
    char source_id[ISP_EVAL_ID_MAX];
    char source_frames[ISP_EVAL_ID_MAX];
    char exposure_group[ISP_EVAL_ID_MAX];
    char arm_a_config[ISP_EVAL_CONFIG_MAX];
    char arm_b_config[ISP_EVAL_CONFIG_MAX];
    char switch_confirmed[8];          /* yes | no */
    char evaluator_version[ISP_EVAL_HTML_VERSION_TEXT_MAX];
    char contract_version[16];
    char verdict[32];                  /* unverified | improved | no_significant_change |
                                          improved_with_cost | worse */
    char verdict_reason[ISP_EVAL_REASON_MAX];
    char side_effect[24];              /* unmeasured | clean | cost */
    char side_effect_note[ISP_EVAL_REASON_MAX];
    char crop_frame_offset[16];

    /* Trace fields. */
    char trace_schema[16];
    char trace_source[ISP_EVAL_ID_MAX];
    char device[ISP_EVAL_ID_MAX];
    char time_basis[ISP_EVAL_NAME_MAX];
    char sync_tolerance_ms[16];
    char frame_count[16];
    char event_count[16];
    char reference_count_text[16]; /* raw summary.txt reference_count value */
    char log_format[24];               /* valid | invalid | unverified */
    char log_format_reason[ISP_EVAL_REASON_MAX];
    char controlled_ab[24];            /* improved | no_significant_change | worse | unverified */
    char controlled_ab_reason[ISP_EVAL_REASON_MAX];
    char hardware_evidence[24];        /* confirmed | not_confirmed | contradicted | unverified */
    char hardware_evidence_reason[ISP_EVAL_REASON_MAX];
    char missing_fields[ISP_EVAL_HTML_LONG_TEXT_MAX];
    char frame_reference_missing[ISP_EVAL_HTML_LONG_TEXT_MAX];

    /* Collections. */
    isp_eval_html_metric metrics[ISP_EVAL_HTML_MAX_METRICS];
    size_t metric_count;
    isp_eval_html_crop_entry crops[ISP_EVAL_HTML_MAX_CROPS];
    size_t crop_count;
    isp_eval_html_crop_error crop_errors[ISP_EVAL_HTML_MAX_CROP_ERRORS];
    size_t crop_error_count;
    isp_eval_html_reference references[ISP_EVAL_HTML_MAX_REFERENCES];
    size_t reference_count;
} isp_eval_html_report;

/*
 * One embedded crop image. When present=true, data_uri must be a heap string
 * of the form "data:image/<png|bmp|jpeg|gif|webp>;base64,<base64>" within
 * ISP_EVAL_HTML_MAX_IMAGE_DATA_URI_BYTES, and width/height are the image
 * pixel dimensions. present=false means the image could not be loaded or
 * embedded; error states why and the renderer shows an honest placeholder
 * (never a fabricated image or a non-data URI).
 */
typedef struct isp_eval_html_image {
    bool present;
    char mime[32]; /* informational; renderer validates the data URI prefix itself */
    uint32_t width;
    uint32_t height;
    char *data_uri; /* heap-owned; released by isp_eval_html_images_free() */
    char error[ISP_EVAL_REASON_MAX];
} isp_eval_html_image;

typedef struct isp_eval_html_roi_images {
    char roi[ISP_EVAL_NAME_MAX];
    isp_eval_html_image off;
    isp_eval_html_image on;
    isp_eval_html_image ab;
    isp_eval_html_image diff;
} isp_eval_html_roi_images;

typedef struct isp_eval_html_images {
    isp_eval_html_roi_images *rois; /* heap array, roi_count entries */
    size_t roi_count;
    char error[ISP_EVAL_REASON_MAX]; /* optional global image-loading note */
} isp_eval_html_images;

/* ------------------------------------------------------------------------- */
/* Model helpers (implemented in src/html_report/html_model.c)               */
/* ------------------------------------------------------------------------- */

void isp_eval_html_report_init(isp_eval_html_report *report);
void isp_eval_html_report_free(isp_eval_html_report *report);

/*
 * Append one zeroed metric/crop/crop_error/reference entry and return a
 * pointer to it, or NULL when report is NULL, a required string is
 * NULL/empty/overlong, or the collection is at its documented limit.
 * add_crop copies roi into the new entry.
 */
isp_eval_html_metric *isp_eval_html_report_add_metric(isp_eval_html_report *report);
isp_eval_html_crop_entry *isp_eval_html_report_add_crop(isp_eval_html_report *report, const char *roi);
isp_eval_html_crop_error *isp_eval_html_report_add_crop_error(isp_eval_html_report *report);
isp_eval_html_reference *isp_eval_html_report_add_reference(isp_eval_html_report *report);

void isp_eval_html_images_init(isp_eval_html_images *images);
void isp_eval_html_images_free(isp_eval_html_images *images);
/*
 * Append a zeroed ROI image entry (reallocating the heap array), or NULL on
 * NULL arguments, invalid/overlong roi name, limit reached or out of memory.
 */
isp_eval_html_roi_images *isp_eval_html_images_add_roi(isp_eval_html_images *images, const char *roi);

/*
 * Copy src into fixed buffer dst (cap bytes) as a NUL-terminated string.
 * Returns false (and leaves dst empty) when dst/cap/src is invalid or src
 * does not fit (len >= cap).
 */
bool isp_eval_html_copy_text(char *dst, size_t cap, const char *src);

/* ------------------------------------------------------------------------- */
/* Presentation layer (implemented in src/html_report; target isp_eval_html_report) */
/* ------------------------------------------------------------------------- */

/*
 * Render a deterministic single-file UTF-8 HTML page with inline CSS only
 * (no JS, no external links/URLs, CSP meta, all report text HTML-escaped and
 * UTF-8-repaired). `images` may be NULL (all listed crops render as honest
 * unavailable placeholders). The renderer never modifies report/images.
 *
 * On success returns ISP_EVAL_OK and stores a malloc'ed NUL-terminated string
 * in *out_html (caller frees with isp_eval_html_free) and its byte length
 * (excluding NUL) in *out_size when out_size is non-NULL.
 *
 * Errors: ISP_EVAL_ERR_INVALID_ARG for NULL args, unknown report kind,
 * non-terminated collection counts, or out_html == NULL; ISP_EVAL_ERR_NO_MEMORY
 * on allocation failure; ISP_EVAL_ERR_UNSUPPORTED when a documented resource
 * limit (per-image data URI/total images/output size) is exceeded. Invalid or
 * oversize individual image data URIs are not fatal: they render as
 * unavailable placeholders with a reason.
 */
isp_eval_status isp_eval_html_render(const isp_eval_html_report *report, const isp_eval_html_images *images,
                                     char **out_html, size_t *out_size, isp_eval_error *err);

void isp_eval_html_free(char *text);

/*
 * Write the same HTML to a NEW file at out_path (parent directory must
 * already exist). Path safety: refuses an empty/overlong path, an existing
 * directory, and an existing file (so input summary.txt/metrics.csv/crops
 * files or any other existing file can never be overwritten). On any write
 * failure or limit overflow the partial output file is removed. Does not
 * create directories and never touches any file other than out_path.
 */
isp_eval_status isp_eval_html_write_file(const isp_eval_html_report *report, const isp_eval_html_images *images,
                                         const char *out_path, isp_eval_error *err);

/* ------------------------------------------------------------------------- */
/* Parser stream contract (implemented in src/html_parse; target isp_eval_html_parse) */
/* ------------------------------------------------------------------------- */

/*
 * Parse an existing v0.5 report directory into *out (caller must have called
 * isp_eval_html_report_init). MUST read ONLY:
 *   <input_dir>/summary.txt  (regular file, <= ISP_EVAL_HTML_MAX_SUMMARY_BYTES)
 *   <input_dir>/metrics.csv  (regular file, <= ISP_EVAL_HTML_MAX_METRICS_CSV_BYTES)
 * Never read crops/, manifests, original media, trace CSV, logs or anything
 * else, never write files and never recompute metrics/verdicts.
 *
 * Requirements (details in docs/html_report.md):
 *   - Detect image `run` vs `trace` from the frozen summary keys; unknown or
 *     ambiguous summaries are ISP_EVAL_ERR_FORMAT.
 *   - Strictly parse the frozen v0.5 key/value lines, metric lines, crop /
 *     crop_error lines and trace reference / missing-field lines; reject
 *     NUL bytes, oversize input, overlong fields, duplicate/conflicting keys
 *     and malformed lines with ISP_EVAL_ERR_FORMAT (never silently truncate).
 *   - metrics.csv is authoritative for metric labels/reasons and RFC4180
 *     text; require the frozen 11-column header and cross-check row count and
 *     metric_id/role/direction/valid against summary `metric:` lines.
 *   - Validate ROI names [A-Za-z0-9_-]{1,63} and crop refs exactly
 *     "crops/<roi>_{off,on,ab,diff}.ppm"; reject path traversal/absolute/
 *     backslash refs with ISP_EVAL_ERR_FORMAT.
 *   - Missing/unreadable summary.txt or metrics.csv -> ISP_EVAL_ERR_MISSING_INPUT
 *     or ISP_EVAL_ERR_IO; oversize/malformed -> ISP_EVAL_ERR_FORMAT.
 *   - Returns OK with fully populated *out; on error *out may be partial and
 *     the caller frees it with isp_eval_html_report_free().
 */
isp_eval_status isp_eval_html_parse_directory(const char *input_dir, isp_eval_html_report *out,
                                              isp_eval_error *err);

/* ------------------------------------------------------------------------- */
/* Image-embedding stream contract (implemented in src/html_image; target isp_eval_html_image) */
/* ------------------------------------------------------------------------- */

/*
 * Load and embed the PPM P6 crops referenced by report->crops into *out
 * (caller must have called isp_eval_html_images_init and later calls
 * isp_eval_html_images_free). MUST read ONLY the referenced crop files under
 * <input_dir>/crops/ and nothing else; never write files.
 *
 * For each report->crops[i] in order, append one out->rois entry with the same
 * roi name and load its off/on/ab/diff refs:
 *   - Re-validate that each ref is exactly
 *     "crops/<roi>_{off,on,ab,diff}.ppm" for a safe ROI name and open only
 *     that resolved regular file; reject absolute paths, "..", "/", "\\" or
 *     any other component with no file open (record image.error).
 *   - Enforce ISP_EVAL_HTML_MAX_IMAGE_SOURCE_BYTES,
 *     ISP_EVAL_HTML_MAX_IMAGE_PIXELS, ISP_EVAL_HTML_MAX_IMAGE_DIMENSION,
 *     exact PPM P6 header (no comments, maxval 255) and pixel payload size.
 *   - Convert RGB8 pixels in pure C11 to a browser-displayable format
 *     (recommended: uncompressed/stored-block PNG, or BMP) and base64-encode
 *     it as "data:image/<png|bmp>;base64,<base64>" within
 *     ISP_EVAL_HTML_MAX_IMAGE_DATA_URI_BYTES; fill mime/width/height/present.
 *   - Never upscale/alter pixels or fabricate an image. Missing, unreadable,
 *     malformed or over-limit individual files set present=false and a clear
 *     error string; processing continues so the report still renders with
 *     honest placeholders. If report->crop_count == 0, read nothing and
 *     return OK with empty *out.
 *   - Fatal statuses are only ISP_EVAL_ERR_INVALID_ARG (bad args/counts),
 *     ISP_EVAL_ERR_NO_MEMORY, or (when cumulative embedded bytes exceed
 *     ISP_EVAL_HTML_MAX_TOTAL_IMAGE_BYTES) clear errors; individual missing
 *     crops are NOT fatal. Error strings must be short human-readable
 *     reasons only: never include absolute/host paths, report directory
 *     paths, raw file contents or pixels (the renderer escapes and displays
 *     them in the HTML page).
 */
isp_eval_status isp_eval_html_load_crop_images(const char *input_dir, const isp_eval_html_report *report,
                                               isp_eval_html_images *out, isp_eval_error *err);

#endif /* ISP_EVAL_HTML_REPORT_H */
