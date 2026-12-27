/*
 * W8: isp-eval A/B comparison report writer.
 *
 * Implements isp_eval_report_write() as frozen in docs/contract.md section 6:
 *   <output_dir>/summary.txt  readable UTF-8 summary
 *   <output_dir>/metrics.csv  UTF-8 metrics table (RFC4180 field escaping)
 *   <output_dir>/crops/<roi>_{off,on,ab,diff}.ppm  same-frame crop images
 *
 * Pure C11 + standard C library; directory creation is the only platform
 * specific call (POSIX mkdir / Windows _mkdir). Colour conversion is always
 * delegated to the frozen core isp_eval_frame_to_rgb8() so OFF, ON, AB and
 * diff images share exactly the same scale and chroma sampling.
 */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "isp_eval/report.h"

#include "isp_eval/frame.h"
#include "isp_eval/p0.h"
#include "isp_eval/roi.h"
#include "isp_eval/source.h"
#include "isp_eval/types.h"

#include <errno.h>
#include <float.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <sys/stat.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#endif

#define CROP_KIND_COUNT 4

static const char *const k_crop_suffixes[CROP_KIND_COUNT] = {
    "_off.ppm",
    "_on.ppm",
    "_ab.ppm",
    "_diff.ppm",
};

typedef enum path_kind {
    PATH_MISSING = 0,
    PATH_DIR = 1,
    PATH_OTHER = 2
} path_kind;

typedef struct crop_report {
    bool ok[ISP_EVAL_MAX_ROIS];
    char reason[ISP_EVAL_MAX_ROIS][ISP_EVAL_REASON_MAX];
    bool global_error;
    char global_reason[ISP_EVAL_REASON_MAX];
} crop_report;

/* ------------------------------------------------------------------------- */
/* Small portability / allocation / text helpers                             */
/* ------------------------------------------------------------------------- */

static bool is_path_sep(char c)
{
    return c == '/' || c == '\\';
}

static int platform_mkdir(const char *path)
{
#ifdef _WIN32
    return _mkdir(path);
#else
    return mkdir(path, 0777);
#endif
}

/* Returns 1 if directory, 0 if exists but not a directory, -1 if missing. */
static int platform_stat_is_dir(const char *path)
{
#ifdef _WIN32
    struct _stat st;
    if (_stat(path, &st) != 0) {
        return -1;
    }
    return (st.st_mode & _S_IFDIR) != 0 ? 1 : 0;
#else
    struct stat st;
    if (stat(path, &st) != 0) {
        return -1;
    }
    return S_ISDIR(st.st_mode) ? 1 : 0;
#endif
}

static path_kind probe_path(const char *path)
{
    int result = platform_stat_is_dir(path);

    if (result < 0) {
        return PATH_MISSING;
    }
    return result != 0 ? PATH_DIR : PATH_OTHER;
}

static bool field_terminated(const char *field, size_t capacity)
{
    return memchr(field, '\0', capacity) != NULL;
}

static bool value_is_finite(double value)
{
    return value == value && value <= DBL_MAX && value >= -DBL_MAX;
}

/* Copy at most cap-1 bytes, replacing CR/LF/control bytes with spaces. */
static void sanitize_copy(char *dst, size_t cap, const char *src)
{
    size_t i = 0;

    if (cap == 0) {
        return;
    }
    if (src != NULL) {
        while (src[i] != '\0' && i + 1 < cap) {
            unsigned char c = (unsigned char)src[i];
            dst[i] = (c < 0x20u || c == 0x7Fu) ? ' ' : src[i];
            ++i;
        }
    }
    dst[i] = '\0';
}

static char *normalize_dir_path(const char *path)
{
    size_t len = strlen(path);
    char *out;

    while (len > 1 && is_path_sep(path[len - 1])) {
        if (len == 3 && path[1] == ':') {
            break;
        }
        --len;
    }
    out = (char *)malloc(len + 1);
    if (out == NULL) {
        return NULL;
    }
    memcpy(out, path, len);
    out[len] = '\0';
    return out;
}

static char *join_path(const char *base, const char *leaf)
{
    size_t base_len = strlen(base);
    size_t leaf_len = strlen(leaf);
    bool need_sep = !(base_len > 0 && is_path_sep(base[base_len - 1]));
    size_t total;
    char *out;

    if (base_len > SIZE_MAX - leaf_len - 2) {
        return NULL;
    }
    total = base_len + leaf_len + (need_sep ? 1u : 0u) + 1u;
    out = (char *)malloc(total);
    if (out == NULL) {
        return NULL;
    }
    memcpy(out, base, base_len);
    if (need_sep) {
        out[base_len++] = '/';
    }
    memcpy(out + base_len, leaf, leaf_len + 1);
    return out;
}

static bool write_lit(FILE *f, const char *text)
{
    return fputs(text, f) != EOF;
}

static bool write_sanitized_fixed(FILE *f, const char *text, size_t max_bytes)
{
    size_t i;

    for (i = 0; i < max_bytes; ++i) {
        unsigned char c = (unsigned char)text[i];
        if (c == '\0') {
            return true;
        }
        if (c < 0x20u || c == 0x7Fu) {
            c = ' ';
        }
        if (fputc((int)c, f) == EOF) {
            return false;
        }
    }
    return true;
}

static bool write_sanitized_cstr(FILE *f, const char *text)
{
    while (*text != '\0') {
        unsigned char c = (unsigned char)*text++;
        if (c < 0x20u || c == 0x7Fu) {
            c = ' ';
        }
        if (fputc((int)c, f) == EOF) {
            return false;
        }
    }
    return true;
}

static bool write_kv_cstr(FILE *f, const char *key, const char *value)
{
    return write_lit(f, key) && write_lit(f, ": ") && write_sanitized_cstr(f, value) && write_lit(f, "\n");
}

static bool write_kv_fixed(FILE *f, const char *key, const char *value, size_t capacity)
{
    return write_lit(f, key) && write_lit(f, ": ") && write_sanitized_fixed(f, value, capacity) &&
           write_lit(f, "\n");
}

static void format_number(char *buf, size_t cap, double value)
{
    int written = snprintf(buf, cap, "%.6g", value);
    size_t i;

    if (written < 0 || (size_t)written >= cap) {
        if (cap >= 3) {
            buf[0] = 'n';
            buf[1] = 'a';
            buf[2] = '\0';
        } else if (cap > 0) {
            buf[0] = '\0';
        }
        return;
    }
    /* Contract requires '.' as decimal point regardless of process locale. */
    for (i = 0; buf[i] != '\0'; ++i) {
        if (buf[i] == ',') {
            buf[i] = '.';
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Argument validation and ROI name safety                                   */
/* ------------------------------------------------------------------------- */

static bool roi_name_is_valid(const char *name)
{
    size_t len;
    size_t i;

    if (!field_terminated(name, ISP_EVAL_NAME_MAX)) {
        return false;
    }
    len = strlen(name);
    if (len == 0 || len >= ISP_EVAL_NAME_MAX) {
        return false;
    }
    for (i = 0; i < len; ++i) {
        char c = name[i];
        bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ||
                  c == '-';
        if (!ok) {
            return false;
        }
    }
    return true;
}

static isp_eval_status validate_arguments(const isp_eval_manifest *manifest, const isp_eval_module_result *result,
                                          const isp_eval_report_options *options, const char *evaluator_version,
                                          isp_eval_error *err)
{
    size_t i;
    size_t j;
    char message[ISP_EVAL_REASON_MAX];

    if (manifest == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "manifest is null");
    }
    if (result == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "result is null");
    }
    if (options == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "options is null");
    }
    if (options->output_dir == NULL || options->output_dir[0] == '\0') {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "options->output_dir is required");
    }
    if (evaluator_version == NULL || evaluator_version[0] == '\0') {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "evaluator_version is required");
    }
    if (manifest->frame_count == 0 || options->crop_frame_offset >= manifest->frame_count) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG,
                                  "crop_frame_offset must be less than manifest frame_count");
    }
    if (result->metric_count > ISP_EVAL_MAX_METRICS) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "result metric_count exceeds maximum");
    }
    if (!field_terminated(result->verdict_reason, sizeof(result->verdict_reason)) ||
        !field_terminated(result->side_effect_note, sizeof(result->side_effect_note))) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "result text field is not NUL-terminated");
    }
    for (i = 0; i < result->metric_count; ++i) {
        const isp_eval_metric_result *metric = &result->metrics[i];
        if (!field_terminated(metric->id, sizeof(metric->id)) ||
            !field_terminated(metric->label, sizeof(metric->label)) ||
            !field_terminated(metric->unit, sizeof(metric->unit)) ||
            !field_terminated(metric->invalid_reason, sizeof(metric->invalid_reason))) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "metric text field is not NUL-terminated");
        }
        if (metric->valid && (!value_is_finite(metric->a_value) || !value_is_finite(metric->b_value))) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "valid metric has non-finite value");
        }
    }
    if (manifest->roi_count > ISP_EVAL_MAX_ROIS) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "manifest roi_count exceeds maximum");
    }
    if (!field_terminated(manifest->arm_a.path, sizeof(manifest->arm_a.path)) ||
        !field_terminated(manifest->arm_b.path, sizeof(manifest->arm_b.path))) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "source path is not NUL-terminated");
    }
    for (i = 0; i < manifest->roi_count; ++i) {
        if (!roi_name_is_valid(manifest->rois[i].name)) {
            (void)snprintf(message, sizeof(message),
                           "invalid roi name at index %lu (allowed: [A-Za-z0-9_-], 1..63 chars)",
                           (unsigned long)i);
            return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, message);
        }
        for (j = 0; j < i; ++j) {
            if (strcmp(manifest->rois[j].name, manifest->rois[i].name) == 0) {
                (void)snprintf(message, sizeof(message), "duplicate roi name at index %lu", (unsigned long)i);
                return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, message);
            }
        }
    }
    return ISP_EVAL_OK;
}

/* ------------------------------------------------------------------------- */
/* Crop generation                                                           */
/* ------------------------------------------------------------------------- */

static bool write_uint_decimal(FILE *f, uint64_t value)
{
    char digits[24];
    size_t count = 0;

    if (value == 0) {
        digits[count++] = '0';
    } else {
        while (value > 0) {
            digits[count++] = (char)('0' + (int)(value % 10u));
            value /= 10u;
        }
    }
    while (count > 0) {
        --count;
        if (fputc((int)(unsigned char)digits[count], f) == EOF) {
            return false;
        }
    }
    return true;
}

static bool write_ppm_header(FILE *f, uint64_t width, uint64_t height)
{
    if (!write_lit(f, "P6\n")) {
        return false;
    }
    if (!write_uint_decimal(f, width)) {
        return false;
    }
    if (fputc(' ', f) == EOF) {
        return false;
    }
    if (!write_uint_decimal(f, height)) {
        return false;
    }
    return write_lit(f, "\n255\n");
}

static bool write_ppm_file(const char *path, uint64_t width, uint64_t height, const uint8_t *pixels, size_t stride)
{
    FILE *f;
    bool ok;
    uint64_t y;
    size_t row_bytes;

    if (width == 0 || height == 0 || width > (uint64_t)(SIZE_MAX / 3u)) {
        return false;
    }
    row_bytes = (size_t)width * 3u;
    f = fopen(path, "wb");
    if (f == NULL) {
        return false;
    }
    ok = write_ppm_header(f, width, height);
    for (y = 0; ok && y < height; ++y) {
        if (fwrite(pixels + (size_t)y * stride, 1, row_bytes, f) != row_bytes) {
            ok = false;
        }
    }
    if (fclose(f) != 0) {
        ok = false;
    }
    if (!ok) {
        (void)remove(path);
    }
    return ok;
}

/*
 * Generate the four crop PPMs for one ROI from already-selected same-frame
 * views. On failure returns false and writes a human-readable reason.
 */
static bool generate_one_crop(const char *crops_dir, const isp_eval_roi *roi, const isp_eval_frame_view *view_a,
                              const isp_eval_frame_view *view_b, char *reason, size_t reason_cap)
{
    isp_eval_error local_err;
    char *paths[CROP_KIND_COUNT];
    uint8_t *rgb_off = NULL;
    uint8_t *rgb_on = NULL;
    uint8_t *rgb_ab = NULL;
    uint8_t *rgb_diff = NULL;
    uint64_t row_bytes;
    uint64_t pixel_bytes;
    uint64_t ab_width;
    uint64_t ab_row_bytes;
    uint64_t ab_bytes;
    uint64_t y;
    size_t k;
    size_t pixel_index;
    char fname[ISP_EVAL_NAME_MAX + 16];
    bool ok = false;

    for (k = 0; k < CROP_KIND_COUNT; ++k) {
        paths[k] = NULL;
    }
    if (reason_cap > 0) {
        reason[0] = '\0';
    }

    isp_eval_error_clear(&local_err);
    if (isp_eval_roi_validate(roi, view_a->width, view_a->height, &local_err) != ISP_EVAL_OK) {
        (void)snprintf(reason, reason_cap, "invalid_roi: %.180s", local_err.message);
        return false;
    }
    if (isp_eval_roi_validate(roi, view_b->width, view_b->height, &local_err) != ISP_EVAL_OK) {
        (void)snprintf(reason, reason_cap, "invalid_roi: %.180s", local_err.message);
        return false;
    }

    row_bytes = (uint64_t)roi->width * 3u;
    if (row_bytes > 0xFFFFFFFFull) {
        (void)snprintf(reason, reason_cap, "roi dimensions too large for rgb_stride");
        return false;
    }
    pixel_bytes = row_bytes * (uint64_t)roi->height;
    if (pixel_bytes > (uint64_t)SIZE_MAX) {
        (void)snprintf(reason, reason_cap, "roi pixel buffer too large");
        return false;
    }
    ab_width = (uint64_t)roi->width * 2u + 4u;
    if (ab_width > SIZE_MAX / 3u) {
        (void)snprintf(reason, reason_cap, "roi side-by-side buffer too large");
        return false;
    }
    ab_row_bytes = ab_width * 3u;
    if (ab_row_bytes > (uint64_t)SIZE_MAX || ab_row_bytes > (uint64_t)SIZE_MAX / (uint64_t)roi->height) {
        (void)snprintf(reason, reason_cap, "roi side-by-side buffer too large");
        return false;
    }
    ab_bytes = ab_row_bytes * (uint64_t)roi->height;
    if (ab_bytes > (uint64_t)SIZE_MAX) {
        (void)snprintf(reason, reason_cap, "roi side-by-side buffer too large");
        return false;
    }

    rgb_off = (uint8_t *)malloc((size_t)pixel_bytes);
    rgb_on = (uint8_t *)malloc((size_t)pixel_bytes);
    rgb_diff = (uint8_t *)malloc((size_t)pixel_bytes);
    rgb_ab = (uint8_t *)malloc((size_t)ab_bytes);
    if (rgb_off == NULL || rgb_on == NULL || rgb_diff == NULL || rgb_ab == NULL) {
        (void)snprintf(reason, reason_cap, "out of memory for crop buffers");
        goto done;
    }

    isp_eval_error_clear(&local_err);
    if (isp_eval_frame_to_rgb8(view_a, roi->x, roi->y, roi->width, roi->height, rgb_off, (uint32_t)row_bytes,
                               &local_err) != ISP_EVAL_OK) {
        (void)snprintf(reason, reason_cap, "arm_a conversion failed: %.180s", local_err.message);
        goto done;
    }
    isp_eval_error_clear(&local_err);
    if (isp_eval_frame_to_rgb8(view_b, roi->x, roi->y, roi->width, roi->height, rgb_on, (uint32_t)row_bytes,
                               &local_err) != ISP_EVAL_OK) {
        (void)snprintf(reason, reason_cap, "arm_b conversion failed: %.180s", local_err.message);
        goto done;
    }

    for (pixel_index = 0; pixel_index < (size_t)pixel_bytes; ++pixel_index) {
        uint8_t a = rgb_off[pixel_index];
        uint8_t b = rgb_on[pixel_index];
        rgb_diff[pixel_index] = (uint8_t)(a >= b ? (a - b) : (b - a));
    }

    for (y = 0; y < (uint64_t)roi->height; ++y) {
        uint8_t *dst = rgb_ab + (size_t)y * (size_t)ab_row_bytes;
        const uint8_t *off_row = rgb_off + (size_t)y * (size_t)row_bytes;
        const uint8_t *on_row = rgb_on + (size_t)y * (size_t)row_bytes;
        memcpy(dst, off_row, (size_t)row_bytes);
        memset(dst + (size_t)row_bytes, 128, 12u);
        memcpy(dst + (size_t)row_bytes + 12u, on_row, (size_t)row_bytes);
    }

    for (k = 0; k < CROP_KIND_COUNT; ++k) {
        int written = snprintf(fname, sizeof(fname), "%s%s", roi->name, k_crop_suffixes[k]);
        if (written < 0 || (size_t)written >= sizeof(fname)) {
            (void)snprintf(reason, reason_cap, "crop file name too long");
            goto done;
        }
        paths[k] = join_path(crops_dir, fname);
        if (paths[k] == NULL) {
            (void)snprintf(reason, reason_cap, "out of memory for crop path");
            goto done;
        }
    }

    ok = write_ppm_file(paths[0], (uint64_t)roi->width, (uint64_t)roi->height, rgb_off, (size_t)row_bytes) &&
         write_ppm_file(paths[1], (uint64_t)roi->width, (uint64_t)roi->height, rgb_on, (size_t)row_bytes) &&
         write_ppm_file(paths[2], ab_width, (uint64_t)roi->height, rgb_ab, (size_t)ab_row_bytes) &&
         write_ppm_file(paths[3], (uint64_t)roi->width, (uint64_t)roi->height, rgb_diff, (size_t)row_bytes);
    if (!ok) {
        for (k = 0; k < CROP_KIND_COUNT; ++k) {
            if (paths[k] != NULL) {
                (void)remove(paths[k]);
            }
        }
        (void)snprintf(reason, reason_cap, "cannot write crop PPM files");
    }

done:
    for (k = 0; k < CROP_KIND_COUNT; ++k) {
        free(paths[k]);
    }
    free(rgb_off);
    free(rgb_on);
    free(rgb_ab);
    free(rgb_diff);
    return ok;
}

static void record_global_crop_error(crop_report *rep, const char *reason)
{
    rep->global_error = true;
    sanitize_copy(rep->global_reason, sizeof(rep->global_reason), reason);
}

static void format_error_tail(const char *prefix, isp_eval_status status, const isp_eval_error *local_err, char *dst,
                              size_t cap)
{
    const char *detail = local_err->message[0] != '\0' ? local_err->message : isp_eval_status_name(status);

    (void)snprintf(dst, cap, "%s: %.180s", prefix, detail);
}

static void generate_crops(const char *crops_dir, const isp_eval_manifest *manifest, uint32_t crop_frame_offset,
                           crop_report *rep)
{
    isp_eval_source *src_a = NULL;
    isp_eval_source *src_b = NULL;
    isp_eval_source_info info_a;
    isp_eval_source_info info_b;
    isp_eval_frame_view view_a;
    isp_eval_frame_view view_b;
    isp_eval_error local_err;
    isp_eval_status status;
    uint64_t target_frame;
    uint64_t k;
    size_t i;
    char message[ISP_EVAL_REASON_MAX];

    if (isp_eval_p0_is_module(manifest->module)) {
        isp_eval_error_clear(&local_err);
        if (isp_eval_p0_check_file_budget(manifest, &local_err) != ISP_EVAL_OK) {
            record_global_crop_error(rep, local_err.message);
            return;
        }
    }

    memset(&info_a, 0, sizeof(info_a));
    memset(&info_b, 0, sizeof(info_b));
    memset(&view_a, 0, sizeof(view_a));
    memset(&view_b, 0, sizeof(view_b));

    isp_eval_error_clear(&local_err);
    status = isp_eval_file_source_open(&manifest->arm_a, &src_a, &local_err);
    if (status != ISP_EVAL_OK) {
        format_error_tail("arm_a open failed", status, &local_err, message, sizeof(message));
        record_global_crop_error(rep, message);
        goto cleanup;
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_file_source_open(&manifest->arm_b, &src_b, &local_err);
    if (status != ISP_EVAL_OK) {
        format_error_tail("arm_b open failed", status, &local_err, message, sizeof(message));
        record_global_crop_error(rep, message);
        goto cleanup;
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(src_a, &info_a, &local_err);
    if (status != ISP_EVAL_OK) {
        format_error_tail("arm_a info failed", status, &local_err, message, sizeof(message));
        record_global_crop_error(rep, message);
        goto cleanup;
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_get_info(src_b, &info_b, &local_err);
    if (status != ISP_EVAL_OK) {
        format_error_tail("arm_b info failed", status, &local_err, message, sizeof(message));
        record_global_crop_error(rep, message);
        goto cleanup;
    }
    if (info_a.width == 0 || info_a.height == 0 || info_a.frame_count == 0) {
        record_global_crop_error(rep, "invalid_source_info: arm_a reported empty dimensions or frames");
        goto cleanup;
    }
    if (info_b.width == 0 || info_b.height == 0 || info_b.frame_count == 0) {
        record_global_crop_error(rep, "invalid_source_info: arm_b reported empty dimensions or frames");
        goto cleanup;
    }

    if (info_a.format != info_b.format) {
        (void)snprintf(message, sizeof(message), "ab_mismatch: format %.32s != %.32s",
                       isp_eval_pixel_format_name(info_a.format), isp_eval_pixel_format_name(info_b.format));
        record_global_crop_error(rep, message);
        goto cleanup;
    }
    if (info_a.width != info_b.width || info_a.height != info_b.height) {
        (void)snprintf(message, sizeof(message), "ab_mismatch: dimensions %lux%lu != %lux%lu",
                       (unsigned long)info_a.width, (unsigned long)info_a.height, (unsigned long)info_b.width,
                       (unsigned long)info_b.height);
        record_global_crop_error(rep, message);
        goto cleanup;
    }
    if (info_a.frame_count != info_b.frame_count) {
        (void)snprintf(message, sizeof(message), "ab_mismatch: frame_count %lu != %lu",
                       (unsigned long)info_a.frame_count, (unsigned long)info_b.frame_count);
        record_global_crop_error(rep, message);
        goto cleanup;
    }
    if (info_a.range != info_b.range) {
        (void)snprintf(message, sizeof(message), "ab_mismatch: range %.32s != %.32s",
                       isp_eval_range_name(info_a.range), isp_eval_range_name(info_b.range));
        record_global_crop_error(rep, message);
        goto cleanup;
    }
    if (info_a.matrix != info_b.matrix) {
        (void)snprintf(message, sizeof(message), "ab_mismatch: matrix %.32s != %.32s",
                       isp_eval_matrix_name(info_a.matrix), isp_eval_matrix_name(info_b.matrix));
        record_global_crop_error(rep, message);
        goto cleanup;
    }

    /*
     * Absolute frame selection: warmup frames are never compared, and the
     * crop frame is start_frame + crop_frame_offset (same frame for A and B).
     */
    target_frame = (uint64_t)manifest->start_frame + (uint64_t)crop_frame_offset;
    if (target_frame >= (uint64_t)info_a.frame_count) {
        if (target_frame <= 0xFFFFFFFFull) {
            (void)snprintf(message, sizeof(message),
                           "crop_frame_out_of_range: frame %lu not available (source has %lu frames)",
                           (unsigned long)target_frame, (unsigned long)info_a.frame_count);
        } else {
            (void)snprintf(message, sizeof(message),
                           "crop_frame_out_of_range: frame index exceeds source frame count");
        }
        record_global_crop_error(rep, message);
        goto cleanup;
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_source_reset(src_a, &local_err);
    if (status != ISP_EVAL_OK) {
        format_error_tail("arm_a reset failed", status, &local_err, message, sizeof(message));
        record_global_crop_error(rep, message);
        goto cleanup;
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_source_reset(src_b, &local_err);
    if (status != ISP_EVAL_OK) {
        format_error_tail("arm_b reset failed", status, &local_err, message, sizeof(message));
        record_global_crop_error(rep, message);
        goto cleanup;
    }

    for (k = 0; k <= target_frame; ++k) {
        isp_eval_error_clear(&local_err);
        status = isp_eval_source_next(src_a, &view_a, &local_err);
        if (status == ISP_EVAL_EOF) {
            (void)snprintf(message, sizeof(message), "arm_a ended before crop frame %lu",
                           (unsigned long)target_frame);
            record_global_crop_error(rep, message);
            goto cleanup;
        }
        if (status != ISP_EVAL_OK) {
            format_error_tail("arm_a read failed", status, &local_err, message, sizeof(message));
            record_global_crop_error(rep, message);
            goto cleanup;
        }
        isp_eval_error_clear(&local_err);
        status = isp_eval_source_next(src_b, &view_b, &local_err);
        if (status == ISP_EVAL_EOF) {
            (void)snprintf(message, sizeof(message), "arm_b ended before crop frame %lu",
                           (unsigned long)target_frame);
            record_global_crop_error(rep, message);
            goto cleanup;
        }
        if (status != ISP_EVAL_OK) {
            format_error_tail("arm_b read failed", status, &local_err, message, sizeof(message));
            record_global_crop_error(rep, message);
            goto cleanup;
        }
    }

    isp_eval_error_clear(&local_err);
    status = isp_eval_frame_validate(&view_a, &local_err);
    if (status != ISP_EVAL_OK) {
        format_error_tail("invalid arm_a frame", status, &local_err, message, sizeof(message));
        record_global_crop_error(rep, message);
        goto cleanup;
    }
    isp_eval_error_clear(&local_err);
    status = isp_eval_frame_validate(&view_b, &local_err);
    if (status != ISP_EVAL_OK) {
        format_error_tail("invalid arm_b frame", status, &local_err, message, sizeof(message));
        record_global_crop_error(rep, message);
        goto cleanup;
    }
    if (view_a.format != view_b.format || view_a.width != view_b.width || view_a.height != view_b.height ||
        view_a.range != view_b.range || view_a.matrix != view_b.matrix) {
        record_global_crop_error(rep, "ab_mismatch: frame metadata differs between arm_a and arm_b");
        goto cleanup;
    }
    if (view_a.format != info_a.format || view_a.width != info_a.width || view_a.height != info_a.height ||
        view_a.range != info_a.range || view_a.matrix != info_a.matrix) {
        record_global_crop_error(rep, "source_info_mismatch: arm_a frame does not match reported source info");
        goto cleanup;
    }
    if (view_b.format != info_b.format || view_b.width != info_b.width || view_b.height != info_b.height ||
        view_b.range != info_b.range || view_b.matrix != info_b.matrix) {
        record_global_crop_error(rep, "source_info_mismatch: arm_b frame does not match reported source info");
        goto cleanup;
    }

    for (i = 0; i < manifest->roi_count; ++i) {
        char roi_reason[ISP_EVAL_REASON_MAX];
        roi_reason[0] = '\0';
        if (generate_one_crop(crops_dir, &manifest->rois[i], &view_a, &view_b, roi_reason, sizeof(roi_reason))) {
            rep->ok[i] = true;
        } else {
            rep->ok[i] = false;
            sanitize_copy(rep->reason[i], sizeof(rep->reason[i]),
                          roi_reason[0] != '\0' ? roi_reason : "crop_failed");
        }
    }

cleanup:
    if (src_a != NULL) {
        isp_eval_source_close(src_a);
    }
    if (src_b != NULL) {
        isp_eval_source_close(src_b);
    }
}

/* ------------------------------------------------------------------------- */
/* summary.txt                                                               */
/* ------------------------------------------------------------------------- */

static const char *provenance_data_note(isp_eval_provenance provenance)
{
    switch (provenance) {
    case ISP_EVAL_PROVENANCE_REAL_DEVICE:
        return "real device ISP output comparison";
    case ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK:
        return "synthetic self-check only; does not validate a real ISP or real-device image quality";
    default:
        return "unknown provenance; comparison not validated";
    }
}

static isp_eval_module effective_module(const isp_eval_manifest *manifest, const isp_eval_module_result *result)
{
    if (manifest->module != ISP_EVAL_MODULE_UNKNOWN) {
        return manifest->module;
    }
    return result->module;
}

static bool write_data_note(FILE *f, const isp_eval_manifest *manifest, isp_eval_module module)
{
    const char *base = provenance_data_note(manifest->provenance);
    char note[384];
    const char *declaration;
    int len;

    if (!isp_eval_p0_is_module(module)) {
        return write_kv_cstr(f, "data_note", base);
    }
    if (manifest->provenance == ISP_EVAL_PROVENANCE_REAL_DEVICE) {
        base = "real-device ISP output declared by operator; provenance not verified by tool";
    }
    declaration = isp_eval_p0_is_temporal(module)
                      ? (manifest->static_scene_confirmed
                             ? "; static_scene_confirmed=yes (operator declaration, not proof)"
                             : "; static scene not confirmed (static_scene_confirmed not affirmed; omitted or no)")
                      : "; chart ROI labels are operator declarations";
    len = snprintf(note, sizeof(note),
                   "%s; requested scoring: start_frame=%lu, frame_count=%lu, warmup_frames=%lu%s;"
                   " crops show one diagnostic pair and do not reproduce the measurements",
                   base, (unsigned long)manifest->start_frame, (unsigned long)manifest->frame_count,
                   (unsigned long)manifest->warmup_frames, declaration);
    return len >= 0 && (size_t)len < sizeof(note) && write_kv_cstr(f, "data_note", note);
}

static bool write_metric_summary_line(FILE *f, const isp_eval_metric_result *metric)
{
    char num_a[32];
    char num_b[32];
    char num_d[32];
    bool ok = true;

    num_a[0] = '\0';
    num_b[0] = '\0';
    num_d[0] = '\0';
    if (metric->valid) {
        format_number(num_a, sizeof(num_a), metric->a_value);
        format_number(num_b, sizeof(num_b), metric->b_value);
        format_number(num_d, sizeof(num_d), metric->b_value - metric->a_value);
    }

    ok = ok && write_lit(f, "metric: ");
    ok = ok && write_sanitized_fixed(f, metric->id, sizeof(metric->id));
    ok = ok && write_lit(f, " | ");
    ok = ok && write_sanitized_fixed(f, metric->label, sizeof(metric->label));
    ok = ok && write_lit(f, " | role=");
    ok = ok && write_lit(f, isp_eval_metric_role_name(metric->role));
    ok = ok && write_lit(f, " | direction=");
    ok = ok && write_lit(f, isp_eval_direction_name(metric->direction));
    ok = ok && write_lit(f, " | unit=");
    ok = ok && write_sanitized_fixed(f, metric->unit, sizeof(metric->unit));
    ok = ok && write_lit(f, " | a=");
    ok = ok && write_lit(f, metric->valid ? num_a : "n/a");
    ok = ok && write_lit(f, " | b=");
    ok = ok && write_lit(f, metric->valid ? num_b : "n/a");
    ok = ok && write_lit(f, " | delta=");
    ok = ok && write_lit(f, metric->valid ? num_d : "n/a");
    ok = ok && write_lit(f, " | valid=");
    ok = ok && write_lit(f, metric->valid ? "true" : "false");
    ok = ok && write_lit(f, " | reason=");
    if (!metric->valid && metric->invalid_reason[0] != '\0') {
        ok = ok && write_sanitized_fixed(f, metric->invalid_reason, sizeof(metric->invalid_reason));
    } else {
        ok = ok && write_lit(f, "-");
    }
    ok = ok && write_lit(f, "\n");
    return ok;
}

static bool write_summary(FILE *f, const isp_eval_manifest *manifest, const isp_eval_module_result *result,
                          const isp_eval_report_options *options, const char *evaluator_version,
                          const crop_report *crops)
{
    char num[32];
    size_t i;
    bool ok = true;

    ok = ok && write_kv_fixed(f, "case_id", manifest->case_id, sizeof(manifest->case_id));
    ok = ok && write_kv_cstr(f, "module", isp_eval_module_name(effective_module(manifest, result)));
    ok = ok && write_kv_fixed(f, "scene", manifest->scene, sizeof(manifest->scene));
    ok = ok && write_kv_cstr(f, "provenance", isp_eval_provenance_name(manifest->provenance));
    ok = ok && write_data_note(f, manifest, effective_module(manifest, result));
    ok = ok && write_kv_fixed(f, "source_id", manifest->source_id, sizeof(manifest->source_id));
    ok = ok && write_kv_fixed(f, "source_frames", manifest->source_frames, sizeof(manifest->source_frames));
    ok = ok && write_kv_fixed(f, "exposure_group", manifest->exposure_group, sizeof(manifest->exposure_group));
    ok = ok && write_kv_fixed(f, "arm_a_config", manifest->arm_a_config, sizeof(manifest->arm_a_config));
    ok = ok && write_kv_fixed(f, "arm_b_config", manifest->arm_b_config, sizeof(manifest->arm_b_config));
    ok = ok && write_kv_cstr(f, "switch_confirmed", manifest->switch_confirmed ? "yes" : "no");
    ok = ok && write_kv_cstr(f, "evaluator_version", evaluator_version);
    (void)snprintf(num, sizeof(num), "%lu", (unsigned long)ISP_EVAL_CONTRACT_VERSION);
    ok = ok && write_kv_cstr(f, "contract_version", num);
    ok = ok && write_kv_cstr(f, "verdict", isp_eval_verdict_name(result->verdict));
    ok = ok && write_kv_fixed(f, "verdict_reason", result->verdict_reason, sizeof(result->verdict_reason));
    ok = ok && write_kv_cstr(f, "side_effect", isp_eval_side_effect_name(result->side_effect_status));
    ok = ok && write_kv_fixed(f, "side_effect_note", result->side_effect_note, sizeof(result->side_effect_note));
    (void)snprintf(num, sizeof(num), "%lu", (unsigned long)options->crop_frame_offset);
    ok = ok && write_kv_cstr(f, "crop_frame_offset", num);

    ok = ok && write_lit(f, "metrics:\n");
    for (i = 0; i < result->metric_count && i < ISP_EVAL_MAX_METRICS; ++i) {
        ok = ok && write_metric_summary_line(f, &result->metrics[i]);
    }

    ok = ok && write_lit(f, "crops:\n");
    if (crops->global_error) {
        ok = ok && write_lit(f, "crop_error: ");
        ok = ok && write_sanitized_fixed(f, crops->global_reason, sizeof(crops->global_reason));
        ok = ok && write_lit(f, "\n");
    } else {
        for (i = 0; i < manifest->roi_count && i < ISP_EVAL_MAX_ROIS; ++i) {
            size_t name_cap;
            const char *name;
            if (!crops->ok[i]) {
                continue;
            }
            name = manifest->rois[i].name;
            name_cap = sizeof(manifest->rois[i].name);
            ok = ok && write_lit(f, "crop: ");
            ok = ok && write_sanitized_fixed(f, name, name_cap);
            ok = ok && write_lit(f, " off=crops/");
            ok = ok && write_sanitized_fixed(f, name, name_cap);
            ok = ok && write_lit(f, "_off.ppm on=crops/");
            ok = ok && write_sanitized_fixed(f, name, name_cap);
            ok = ok && write_lit(f, "_on.ppm ab=crops/");
            ok = ok && write_sanitized_fixed(f, name, name_cap);
            ok = ok && write_lit(f, "_ab.ppm diff=crops/");
            ok = ok && write_sanitized_fixed(f, name, name_cap);
            ok = ok && write_lit(f, "_diff.ppm\n");
        }
        for (i = 0; i < manifest->roi_count && i < ISP_EVAL_MAX_ROIS; ++i) {
            const char *reason;
            if (crops->ok[i]) {
                continue;
            }
            reason = crops->reason[i][0] != '\0' ? crops->reason[i] : "crop_failed";
            ok = ok && write_lit(f, "crop_error: ");
            ok = ok && write_sanitized_fixed(f, manifest->rois[i].name, sizeof(manifest->rois[i].name));
            ok = ok && write_lit(f, ": ");
            ok = ok && write_sanitized_fixed(f, reason, sizeof(crops->reason[i]));
            ok = ok && write_lit(f, "\n");
        }
    }
    return ok;
}

/* ------------------------------------------------------------------------- */
/* metrics.csv                                                               */
/* ------------------------------------------------------------------------- */

static bool csv_write_field(FILE *f, const char *text)
{
    const char *p;
    bool needs_quotes = false;

    for (p = text; *p != '\0'; ++p) {
        if (*p == ',' || *p == '"' || *p == '\r' || *p == '\n') {
            needs_quotes = true;
            break;
        }
    }
    if (!needs_quotes) {
        return fputs(text, f) != EOF;
    }
    if (fputc('"', f) == EOF) {
        return false;
    }
    for (p = text; *p != '\0'; ++p) {
        if (*p == '"') {
            if (fputc('"', f) == EOF || fputc('"', f) == EOF) {
                return false;
            }
        } else if (fputc((int)(unsigned char)*p, f) == EOF) {
            return false;
        }
    }
    return fputc('"', f) != EOF;
}

static bool csv_write_field_comma(FILE *f, const char *text)
{
    return csv_write_field(f, text) && fputc(',', f) != EOF;
}

static bool write_metrics_csv(FILE *f, const isp_eval_manifest *manifest, const isp_eval_module_result *result)
{
    size_t i;
    const char *module_token = isp_eval_module_name(effective_module(manifest, result));
    bool ok = write_lit(f, "module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason\n");

    for (i = 0; ok && i < result->metric_count && i < ISP_EVAL_MAX_METRICS; ++i) {
        const isp_eval_metric_result *metric = &result->metrics[i];
        char num_a[32];
        char num_b[32];
        char num_d[32];

        num_a[0] = '\0';
        num_b[0] = '\0';
        num_d[0] = '\0';
        if (metric->valid) {
            format_number(num_a, sizeof(num_a), metric->a_value);
            format_number(num_b, sizeof(num_b), metric->b_value);
            format_number(num_d, sizeof(num_d), metric->b_value - metric->a_value);
        }

        ok = csv_write_field_comma(f, module_token);
        ok = ok && csv_write_field_comma(f, metric->id);
        ok = ok && csv_write_field_comma(f, metric->label);
        ok = ok && csv_write_field_comma(f, isp_eval_metric_role_name(metric->role));
        ok = ok && csv_write_field_comma(f, isp_eval_direction_name(metric->direction));
        ok = ok && csv_write_field_comma(f, metric->unit);
        ok = ok && csv_write_field_comma(f, metric->valid ? num_a : "");
        ok = ok && csv_write_field_comma(f, metric->valid ? num_b : "");
        ok = ok && csv_write_field_comma(f, metric->valid ? num_d : "");
        ok = ok && csv_write_field_comma(f, metric->valid ? "true" : "false");
        ok = ok && csv_write_field(f, metric->valid ? "" : metric->invalid_reason);
        ok = ok && fputc('\n', f) != EOF;
    }
    return ok;
}

/* ------------------------------------------------------------------------- */
/* Public entry point                                                        */
/* ------------------------------------------------------------------------- */

isp_eval_status isp_eval_report_write(const isp_eval_manifest *manifest, const isp_eval_module_result *result,
                                      const isp_eval_report_options *options, const char *evaluator_version,
                                      isp_eval_error *err)
{
    isp_eval_status status;
    char *out_dir = NULL;
    char *crops_dir = NULL;
    char *summary_path = NULL;
    char *metrics_path = NULL;
    crop_report crops;
    path_kind kind;
    FILE *f = NULL;
    bool write_ok;

    memset(&crops, 0, sizeof(crops));
    status = validate_arguments(manifest, result, options, evaluator_version, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }

    out_dir = normalize_dir_path(options->output_dir);
    if (out_dir == NULL) {
        status = isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory allocating output path");
        goto done;
    }

    kind = probe_path(out_dir);
    if (kind == PATH_OTHER) {
        status = isp_eval_error_set(err, ISP_EVAL_ERR_IO, "output_dir exists and is not a directory");
        goto done;
    }
    if (kind == PATH_MISSING) {
        if (platform_mkdir(out_dir) != 0 && probe_path(out_dir) != PATH_DIR) {
            status = isp_eval_error_set(err, ISP_EVAL_ERR_IO, "cannot create output_dir (parent must exist)");
            goto done;
        }
    }

    crops_dir = join_path(out_dir, ISP_EVAL_REPORT_CROPS_DIR);
    if (crops_dir == NULL) {
        status = isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory allocating crops path");
        goto done;
    }
    kind = probe_path(crops_dir);
    if (kind == PATH_OTHER) {
        record_global_crop_error(&crops, "crops path exists and is not a directory");
    } else if (kind == PATH_MISSING) {
        if (platform_mkdir(crops_dir) != 0 && probe_path(crops_dir) != PATH_DIR) {
            record_global_crop_error(&crops, "cannot create crops directory");
        } else if (manifest->roi_count == 0) {
            record_global_crop_error(&crops, "missing_roi");
        } else {
            generate_crops(crops_dir, manifest, options->crop_frame_offset, &crops);
        }
    } else if (manifest->roi_count == 0) {
        record_global_crop_error(&crops, "missing_roi");
    } else {
        generate_crops(crops_dir, manifest, options->crop_frame_offset, &crops);
    }

    summary_path = join_path(out_dir, ISP_EVAL_REPORT_SUMMARY_FILE);
    if (summary_path == NULL) {
        status = isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory allocating summary path");
        goto done;
    }
    f = fopen(summary_path, "wb");
    if (f == NULL) {
        status = isp_eval_error_set(err, ISP_EVAL_ERR_IO, "cannot write summary.txt");
        goto done;
    }
    write_ok = write_summary(f, manifest, result, options, evaluator_version, &crops);
    if (fclose(f) != 0) {
        write_ok = false;
    }
    f = NULL;
    if (!write_ok) {
        (void)remove(summary_path);
        status = isp_eval_error_set(err, ISP_EVAL_ERR_IO, "cannot write summary.txt");
        goto done;
    }

    metrics_path = join_path(out_dir, ISP_EVAL_REPORT_METRICS_FILE);
    if (metrics_path == NULL) {
        status = isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory allocating metrics path");
        goto done;
    }
    f = fopen(metrics_path, "wb");
    if (f == NULL) {
        status = isp_eval_error_set(err, ISP_EVAL_ERR_IO, "cannot write metrics.csv");
        goto done;
    }
    write_ok = write_metrics_csv(f, manifest, result);
    if (fclose(f) != 0) {
        write_ok = false;
    }
    f = NULL;
    if (!write_ok) {
        (void)remove(metrics_path);
        status = isp_eval_error_set(err, ISP_EVAL_ERR_IO, "cannot write metrics.csv");
        goto done;
    }

    status = ISP_EVAL_OK;

done:
    if (f != NULL) {
        (void)fclose(f);
    }
    free(out_dir);
    free(crops_dir);
    free(summary_path);
    free(metrics_path);
    return status;
}
