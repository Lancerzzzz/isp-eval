#ifndef ISP_EVAL_TYPES_H
#define ISP_EVAL_TYPES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Contract version of the public headers and manifest schema (schema = 1). */
#define ISP_EVAL_CONTRACT_VERSION 1
#define ISP_EVAL_VERSION_STRING "0.8.1"

/* Fixed buffer sizes (including the terminating NUL). */
#define ISP_EVAL_NAME_MAX 64
#define ISP_EVAL_LABEL_MAX 96
#define ISP_EVAL_ID_MAX 128
#define ISP_EVAL_REASON_MAX 256
#define ISP_EVAL_CONFIG_MAX 256
#define ISP_EVAL_PATH_MAX 1024
#define ISP_EVAL_UNIT_MAX 32
#define ISP_EVAL_METRIC_ID_MAX 64

#define ISP_EVAL_MAX_METRICS 16
#define ISP_EVAL_MAX_ROIS 16

typedef enum isp_eval_module {
    ISP_EVAL_MODULE_UNKNOWN = 0,
    ISP_EVAL_MODULE_3DNR = 1,
    ISP_EVAL_MODULE_HDR = 2,
    ISP_EVAL_MODULE_WDR = 3,
    ISP_EVAL_MODULE_ALSC = 4,
    ISP_EVAL_MODULE_CCM = 5,
    ISP_EVAL_MODULE_DEMOSAIC = 6,
    /* Next-batch additive module ids (schema 1 unchanged). */
    ISP_EVAL_MODULE_LUMA_NR = 7,
    ISP_EVAL_MODULE_CHROMA_NR = 8,
    ISP_EVAL_MODULE_SHARPNESS = 9,
    ISP_EVAL_MODULE_DPC = 10,
    ISP_EVAL_MODULE_DESPIKE = 11,
    /* v0.3 additive module ids (schema 1 unchanged; output-domain only). */
    ISP_EVAL_MODULE_OBC = 12,
    ISP_EVAL_MODULE_LSC = 13,
    ISP_EVAL_MODULE_CROSSTALK = 14,
    ISP_EVAL_MODULE_FALSE_COLOR = 15,
    ISP_EVAL_MODULE_PFC = 16,
    /* v0.4 additive module ids (schema 1 unchanged; target-referenced offline output-domain). */
    ISP_EVAL_MODULE_COLOR_TO_GRAY = 17,
    ISP_EVAL_MODULE_HSV = 18,
    ISP_EVAL_MODULE_SATURATION = 19,
    ISP_EVAL_MODULE_CONTRAST_BRIGHTNESS = 20,
    ISP_EVAL_MODULE_GAMMA = 21,
    ISP_EVAL_MODULE_ADAPTIVE_GAMMA = 22,
    ISP_EVAL_MODULE_COLOR_TRANSFORM = 23,
    ISP_EVAL_MODULE_DEHAZE = 24,
    ISP_EVAL_MODULE_TEMPERATURE_COMPENSATION = 25,
    /* Opt-in output evaluators; existing module ids are never auto-routed. */
    ISP_EVAL_MODULE_FALSE_COLOR_CHART = 26,
    ISP_EVAL_MODULE_LUMA_NR_MULTIFRAME = 27,
    ISP_EVAL_MODULE_CHROMA_NR_MULTIFRAME = 28
} isp_eval_module;

typedef enum isp_eval_provenance {
    ISP_EVAL_PROVENANCE_UNKNOWN = 0,
    ISP_EVAL_PROVENANCE_REAL_DEVICE = 1,
    ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK = 2
} isp_eval_provenance;

typedef enum isp_eval_pixel_format {
    ISP_EVAL_PIX_UNKNOWN = 0,
    ISP_EVAL_PIX_NV12 = 1,  /* 8-bit Y plane + interleaved UV plane, 4:2:0 */
    ISP_EVAL_PIX_RGB24 = 2  /* packed RGB8, PPM P6, full range, sRGB-coded */
} isp_eval_pixel_format;

typedef enum isp_eval_yuv_range {
    ISP_EVAL_RANGE_UNKNOWN = 0,
    ISP_EVAL_RANGE_LIMITED = 1, /* Y 16..235, C 16..240 */
    ISP_EVAL_RANGE_FULL = 2     /* Y 0..255, C 0..255 */
} isp_eval_yuv_range;

typedef enum isp_eval_yuv_matrix {
    ISP_EVAL_MATRIX_UNKNOWN = 0,
    ISP_EVAL_MATRIX_BT601 = 1,
    ISP_EVAL_MATRIX_BT709 = 2,
    ISP_EVAL_MATRIX_RGB = 3 /* RGB24 only; never valid for NV12 */
} isp_eval_yuv_matrix;

typedef enum isp_eval_roi_role {
    ISP_EVAL_ROI_ROLE_UNKNOWN = 0,
    ISP_EVAL_ROI_PRIMARY = 1, /* target measurement region */
    ISP_EVAL_ROI_GUARD = 2    /* side-effect / anti-misjudgment region */
} isp_eval_roi_role;

typedef enum isp_eval_ref_kind {
    ISP_EVAL_REF_COLOR_CHART = 0,
    ISP_EVAL_REF_FULL_COLOR = 1,
    ISP_EVAL_REF_DARK = 2,
    ISP_EVAL_REF_BRIGHT = 3,
    ISP_EVAL_REF_MOTION = 4,
    ISP_EVAL_REF_TEXTURE = 5,
    ISP_EVAL_REF_KIND_COUNT = 6
} isp_eval_ref_kind;

/*
 * Region of interest in full-resolution luma pixel coordinates:
 * origin top-left, x/y are 0-based, [x, x+width) x [y, y+height).
 */
typedef struct isp_eval_roi {
    char name[ISP_EVAL_NAME_MAX];
    uint32_t x;
    uint32_t y;
    uint32_t width;
    uint32_t height;
    isp_eval_roi_role role;
} isp_eval_roi;

/*
 * Borrowed view of one frame. The owner (source or caller) keeps the
 * pixel memory alive; consumers must not free or modify it.
 *
 * NV12:   data[0] = Y plane (stride[0] bytes/row, height rows),
 *         data[1] = interleaved UV plane (stride[1] bytes/row,
 *         height/2 rows, U at even byte, V at odd byte).
 *         range is LIMITED or FULL, matrix is BT601 or BT709.
 * RGB24:  data[0] = packed R,G,B bytes (stride[0] >= width*3, height rows),
 *         data[1] = NULL, stride[1] = 0,
 *         range = FULL, matrix = RGB.
 */
typedef struct isp_eval_frame_view {
    isp_eval_pixel_format format;
    uint32_t width;
    uint32_t height;
    const uint8_t *data[2];
    uint32_t stride[2];
    isp_eval_yuv_range range;
    isp_eval_yuv_matrix matrix;
} isp_eval_frame_view;

typedef struct isp_eval_source_info {
    isp_eval_pixel_format format;
    uint32_t width;
    uint32_t height;
    uint32_t frame_count;
    isp_eval_yuv_range range;
    isp_eval_yuv_matrix matrix;
} isp_eval_source_info;

/*
 * Source description as stored in the manifest. For format = ppm the
 * manifest must not spell out stride/range/matrix keys; the loader fills
 * stride_y = width*3, stride_uv = 0, range = FULL, matrix = RGB.
 */
typedef struct isp_eval_source_spec {
    char path[ISP_EVAL_PATH_MAX];
    isp_eval_pixel_format format;
    uint32_t width;
    uint32_t height;
    uint32_t frames;
    uint32_t stride_y;
    uint32_t stride_uv;
    isp_eval_yuv_range range;
    isp_eval_yuv_matrix matrix;
} isp_eval_source_spec;

typedef struct isp_eval_ref_spec {
    bool present; /* [ref.<kind>] section exists */
    bool valid;   /* valid = yes */
    char invalid_reason[ISP_EVAL_REASON_MAX];
    isp_eval_source_spec source; /* meaningful only when present && valid */
    /* color_chart only, meaningful when present && valid: */
    uint32_t chart_cols;
    uint32_t chart_rows;
    uint32_t chart_inset;
} isp_eval_ref_spec;

/*
 * Parsed manifest (schema = 1). Owned by the caller as a plain struct; the
 * loader fills it without heap allocation. Zero-initialise before loading.
 */
typedef struct isp_eval_manifest {
    uint32_t schema_version;
    isp_eval_provenance provenance;
    char case_id[ISP_EVAL_NAME_MAX];
    isp_eval_module module;
    char scene[ISP_EVAL_NAME_MAX];
    char description[ISP_EVAL_REASON_MAX];
    char source_id[ISP_EVAL_ID_MAX];     /* input material / dataset identifier */
    char source_frames[ISP_EVAL_ID_MAX]; /* source frame range reference */
    char exposure_group[ISP_EVAL_ID_MAX];/* exposure group reference */
    char arm_a_config[ISP_EVAL_CONFIG_MAX];
    char arm_b_config[ISP_EVAL_CONFIG_MAX];
    bool switch_confirmed;
    uint32_t start_frame;   /* absolute 0-based first compared frame */
    uint32_t frame_count;   /* number of compared frames, >= 1 */
    uint32_t warmup_frames; /* frames before start_frame, <= start_frame */
    isp_eval_source_spec arm_a;
    isp_eval_source_spec arm_b;
    isp_eval_ref_spec refs[ISP_EVAL_REF_KIND_COUNT];
    isp_eval_roi rois[ISP_EVAL_MAX_ROIS];
    size_t roi_count;
    bool static_scene_confirmed; /* optional [case] key, NR multiframe only; declaration, not proof */
} isp_eval_manifest;

/* Token <-> enum helpers. Names are the exact manifest/report tokens. */
const char *isp_eval_module_name(isp_eval_module module);
bool isp_eval_module_from_name(const char *name, isp_eval_module *out);
const char *isp_eval_provenance_name(isp_eval_provenance provenance);
bool isp_eval_provenance_from_name(const char *name, isp_eval_provenance *out);
const char *isp_eval_pixel_format_name(isp_eval_pixel_format format);
bool isp_eval_pixel_format_from_name(const char *name, isp_eval_pixel_format *out);
const char *isp_eval_range_name(isp_eval_yuv_range range);
bool isp_eval_range_from_name(const char *name, isp_eval_yuv_range *out);
const char *isp_eval_matrix_name(isp_eval_yuv_matrix matrix);
bool isp_eval_matrix_from_name(const char *name, isp_eval_yuv_matrix *out);
const char *isp_eval_roi_role_name(isp_eval_roi_role role);
bool isp_eval_roi_role_from_name(const char *name, isp_eval_roi_role *out);
const char *isp_eval_ref_kind_name(isp_eval_ref_kind kind);
bool isp_eval_ref_kind_from_name(const char *name, isp_eval_ref_kind *out);

#endif /* ISP_EVAL_TYPES_H */
