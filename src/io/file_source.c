#include "isp_eval/source.h"

#include "io_util.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct file_impl {
    FILE *fp;
    uint8_t *buf;
    size_t buf_size;
    isp_eval_pixel_format format;
    uint32_t width;
    uint32_t height;
    uint32_t frame_count;
    isp_eval_yuv_range range;
    isp_eval_yuv_matrix matrix;
    uint32_t stride_y;
    uint32_t stride_uv;
    uint64_t raster_offset;
    uint32_t next_index;
} file_impl;

static bool seek_to(FILE *fp, uint64_t offset, isp_eval_error *err)
{
#if defined(_WIN32)
    if (offset > (uint64_t)INT64_MAX) {
        (void)isp_eval_error_set(err, ISP_EVAL_ERR_IO, "seek offset is out of range");
        return false;
    }
    if (_fseeki64(fp, (long long)offset, SEEK_SET) != 0) {
        (void)isp_eval_error_set(err, ISP_EVAL_ERR_IO, "cannot seek source file");
        return false;
    }
#else
    if (offset > (uint64_t)LONG_MAX) {
        (void)isp_eval_error_set(err, ISP_EVAL_ERR_IO, "seek offset is out of range");
        return false;
    }
    if (fseek(fp, (long)offset, SEEK_SET) != 0) {
        (void)isp_eval_error_set(err, ISP_EVAL_ERR_IO, "cannot seek source file");
        return false;
    }
#endif
    return true;
}

static bool get_file_size(FILE *fp, uint64_t *out_size, isp_eval_error *err)
{
#if defined(_WIN32)
    long long size;

    if (_fseeki64(fp, 0, SEEK_END) != 0) {
        (void)isp_eval_error_set(err, ISP_EVAL_ERR_IO, "cannot seek source file");
        return false;
    }
    size = _ftelli64(fp);
    if (size < 0) {
        (void)isp_eval_error_set(err, ISP_EVAL_ERR_IO, "cannot determine source file size");
        return false;
    }
    *out_size = (uint64_t)size;
#else
    long size;

    if (fseek(fp, 0, SEEK_END) != 0) {
        (void)isp_eval_error_set(err, ISP_EVAL_ERR_IO, "cannot seek source file");
        return false;
    }
    size = ftell(fp);
    if (size < 0) {
        (void)isp_eval_error_set(err, ISP_EVAL_ERR_IO, "cannot determine source file size");
        return false;
    }
    *out_size = (uint64_t)size;
#endif
    return true;
}

static isp_eval_status size_mismatch_error(isp_eval_error *err, const char *kind, uint64_t expected, uint64_t actual)
{
    char expected_text[32];
    char actual_text[32];
    char message[ISP_EVAL_REASON_MAX];

    io_format_u64(expected, expected_text, sizeof(expected_text));
    io_format_u64(actual, actual_text, sizeof(actual_text));
    (void)snprintf(message, sizeof(message), "%s file size mismatch: expected %s bytes, got %s bytes", kind,
                   expected_text, actual_text);
    return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, message);
}

static bool ppm_is_space(int ch)
{
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n' || ch == '\v' || ch == '\f';
}

typedef struct ppm_reader {
    FILE *fp;
    uint64_t consumed;
} ppm_reader;

static int ppm_getc(ppm_reader *pr)
{
    int c = fgetc(pr->fp);

    if (c != EOF) {
        ++pr->consumed;
    }
    return c;
}

static isp_eval_status ppm_skip_comment(ppm_reader *pr, isp_eval_error *err)
{
    for (;;) {
        int c = ppm_getc(pr);

        if (c == EOF) {
            if (ferror(pr->fp)) {
                return isp_eval_error_set(err, ISP_EVAL_ERR_IO, "error reading ppm header");
            }
            return ISP_EVAL_OK;
        }
        if (c == '\n') {
            return ISP_EVAL_OK;
        }
    }
}

static isp_eval_status ppm_read_uint(ppm_reader *pr, uint32_t *out, int *delim, isp_eval_error *err)
{
    int c;
    uint64_t value = 0;

    for (;;) {
        c = ppm_getc(pr);
        if (c == EOF) {
            if (ferror(pr->fp)) {
                return isp_eval_error_set(err, ISP_EVAL_ERR_IO, "error reading ppm header");
            }
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "truncated ppm header");
        }
        if (ppm_is_space(c)) {
            continue;
        }
        if (c == '#') {
            isp_eval_status st = ppm_skip_comment(pr, err);

            if (st != ISP_EVAL_OK) {
                return st;
            }
            continue;
        }
        break;
    }
    if (c < '0' || c > '9') {
        return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "invalid token in ppm header");
    }
    while (c >= '0' && c <= '9') {
        uint64_t digit = (uint64_t)(c - '0');

        if (value > (UINT32_MAX - digit) / 10u) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "number out of range in ppm header");
        }
        value = value * 10u + digit;
        c = ppm_getc(pr);
    }
    if (c == EOF && ferror(pr->fp)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_IO, "error reading ppm header");
    }
    *out = (uint32_t)value;
    *delim = c;
    return ISP_EVAL_OK;
}

static isp_eval_status ppm_after_dimension_delimiter(ppm_reader *pr, int delim, isp_eval_error *err)
{
    if (delim == EOF) {
        if (ferror(pr->fp)) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_IO, "error reading ppm header");
        }
        return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "truncated ppm header");
    }
    if (ppm_is_space(delim)) {
        return ISP_EVAL_OK;
    }
    if (delim == '#') {
        return ppm_skip_comment(pr, err);
    }
    return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "invalid separator in ppm header");
}

static isp_eval_status parse_ppm_header(FILE *fp, uint32_t *width, uint32_t *height, uint64_t *header_len,
                                        isp_eval_error *err)
{
    ppm_reader pr;
    int c1;
    int c2;
    int delim;
    uint32_t w;
    uint32_t h;
    uint32_t maxval;
    isp_eval_status st;

    pr.fp = fp;
    pr.consumed = 0u;
    c1 = ppm_getc(&pr);
    c2 = ppm_getc(&pr);
    if (c1 == EOF || c2 == EOF) {
        if (ferror(fp)) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_IO, "error reading ppm header");
        }
        return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "truncated ppm header (missing magic)");
    }
    if (c1 != 'P' || c2 != '6') {
        return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "unsupported ppm magic (expected P6)");
    }
    delim = ppm_getc(&pr);
    if (delim == EOF) {
        if (ferror(fp)) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_IO, "error reading ppm header");
        }
        return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "truncated ppm header");
    }
    if (ppm_is_space(delim)) {
        /* Consumed the separator after the magic. */
    } else if (delim == '#') {
        st = ppm_skip_comment(&pr, err);
        if (st != ISP_EVAL_OK) {
            return st;
        }
    } else {
        return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "invalid byte after ppm magic");
    }
    st = ppm_read_uint(&pr, &w, &delim, err);
    if (st != ISP_EVAL_OK) {
        return st;
    }
    st = ppm_after_dimension_delimiter(&pr, delim, err);
    if (st != ISP_EVAL_OK) {
        return st;
    }
    st = ppm_read_uint(&pr, &h, &delim, err);
    if (st != ISP_EVAL_OK) {
        return st;
    }
    st = ppm_after_dimension_delimiter(&pr, delim, err);
    if (st != ISP_EVAL_OK) {
        return st;
    }
    st = ppm_read_uint(&pr, &maxval, &delim, err);
    if (st != ISP_EVAL_OK) {
        return st;
    }
    if (maxval != 255u) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "ppm maxval must be 255");
    }
    if (delim == EOF) {
        if (ferror(fp)) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_IO, "error reading ppm header");
        }
        return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "truncated ppm header: missing maxval separator");
    }
    if (!ppm_is_space(delim)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT,
                                  "ppm maxval must be followed by exactly one whitespace byte");
    }
    *width = w;
    *height = h;
    *header_len = pr.consumed;
    return ISP_EVAL_OK;
}

static isp_eval_status file_info(const isp_eval_source *source, isp_eval_source_info *out_info, isp_eval_error *err)
{
    const file_impl *impl;

    if (source == NULL || source->impl == NULL || out_info == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "source or out_info is null");
    }
    impl = (const file_impl *)source->impl;
    out_info->format = impl->format;
    out_info->width = impl->width;
    out_info->height = impl->height;
    out_info->frame_count = impl->frame_count;
    out_info->range = impl->range;
    out_info->matrix = impl->matrix;
    return ISP_EVAL_OK;
}

static isp_eval_status file_reset(isp_eval_source *source, isp_eval_error *err)
{
    file_impl *impl;

    if (source == NULL || source->impl == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "source is null");
    }
    impl = (file_impl *)source->impl;
    if (!seek_to(impl->fp, impl->raster_offset, err)) {
        return err != NULL ? err->status : ISP_EVAL_ERR_IO;
    }
    impl->next_index = 0u;
    return ISP_EVAL_OK;
}

static isp_eval_status file_next(isp_eval_source *source, isp_eval_frame_view *out_frame, isp_eval_error *err)
{
    file_impl *impl;
    size_t got;
    char message[ISP_EVAL_REASON_MAX];

    if (source == NULL || source->impl == NULL || out_frame == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "source or out_frame is null");
    }
    impl = (file_impl *)source->impl;
    memset(out_frame, 0, sizeof(*out_frame));
    if (impl->next_index >= impl->frame_count) {
        return ISP_EVAL_EOF;
    }
    got = fread(impl->buf, 1u, impl->buf_size, impl->fp);
    if (got != impl->buf_size) {
        if (ferror(impl->fp)) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_IO, "error reading source frame data");
        }
        (void)snprintf(message, sizeof(message), "source file truncated while reading frame %lu",
                       (unsigned long)impl->next_index);
        return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, message);
    }
    out_frame->format = impl->format;
    out_frame->width = impl->width;
    out_frame->height = impl->height;
    if (impl->format == ISP_EVAL_PIX_NV12) {
        out_frame->data[0] = impl->buf;
        out_frame->data[1] = impl->buf + (size_t)impl->stride_y * (size_t)impl->height;
        out_frame->stride[0] = impl->stride_y;
        out_frame->stride[1] = impl->stride_uv;
        out_frame->range = impl->range;
        out_frame->matrix = impl->matrix;
    } else {
        out_frame->data[0] = impl->buf;
        out_frame->data[1] = NULL;
        out_frame->stride[0] = impl->stride_y;
        out_frame->stride[1] = 0u;
        out_frame->range = ISP_EVAL_RANGE_FULL;
        out_frame->matrix = ISP_EVAL_MATRIX_RGB;
    }
    ++impl->next_index;
    return ISP_EVAL_OK;
}

static void file_close(isp_eval_source *source)
{
    file_impl *impl;

    if (source == NULL) {
        return;
    }
    impl = (file_impl *)source->impl;
    if (impl != NULL) {
        if (impl->fp != NULL) {
            (void)fclose(impl->fp);
            impl->fp = NULL;
        }
        free(impl->buf);
        impl->buf = NULL;
        free(impl);
    }
    free(source);
}

static const isp_eval_source_ops file_ops = {file_info, file_reset, file_next, file_close};

static bool spec_path_terminated(const isp_eval_source_spec *spec)
{
    return memchr(spec->path, '\0', sizeof(spec->path)) != NULL;
}

isp_eval_status isp_eval_file_source_open(const isp_eval_source_spec *spec, isp_eval_source **out_source,
                                          isp_eval_error *err)
{
    file_impl *impl = NULL;
    isp_eval_source *source = NULL;
    FILE *fp = NULL;
    uint8_t *buf = NULL;
    isp_eval_status st = ISP_EVAL_OK;
    uint64_t actual_size = 0u;
    uint64_t expected_size = 0u;
    uint64_t buf_bytes = 0u;
    uint64_t raster_offset = 0u;
    uint32_t stride_y = 0u;
    uint32_t stride_uv = 0u;
    uint32_t frame_count = 0u;
    isp_eval_yuv_range range = ISP_EVAL_RANGE_UNKNOWN;
    isp_eval_yuv_matrix matrix = ISP_EVAL_MATRIX_UNKNOWN;
    isp_eval_pixel_format format;

    if (out_source == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "out_source is null");
    }
    *out_source = NULL;
    if (spec == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "spec is null");
    }
    if (!spec_path_terminated(spec) || spec->path[0] == '\0') {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "source path is empty or not terminated");
    }
    format = spec->format;
    if (format == ISP_EVAL_PIX_NV12) {
        uint64_t y_bytes;
        uint64_t uv_bytes;

        if (spec->width < 2u || spec->height < 2u || (spec->width % 2u) != 0u || (spec->height % 2u) != 0u) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT,
                                      "nv12 width and height must be even and >= 2");
        }
        if (spec->frames == 0u) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "nv12 frames must be >= 1");
        }
        if (spec->stride_y < spec->width) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "nv12 stride_y must be >= width");
        }
        if (spec->stride_uv < spec->width || (spec->stride_uv % 2u) != 0u) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "nv12 stride_uv must be >= width and even");
        }
        if (spec->range != ISP_EVAL_RANGE_LIMITED && spec->range != ISP_EVAL_RANGE_FULL) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "nv12 range must be limited or full");
        }
        if (spec->matrix != ISP_EVAL_MATRIX_BT601 && spec->matrix != ISP_EVAL_MATRIX_BT709) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "nv12 matrix must be bt601 or bt709");
        }
        if (!io_mul_u64((uint64_t)spec->stride_y, (uint64_t)spec->height, &y_bytes) ||
            !io_mul_u64((uint64_t)spec->stride_uv, (uint64_t)(spec->height / 2u), &uv_bytes) ||
            !io_add_u64(y_bytes, uv_bytes, &buf_bytes)) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "nv12 frame size overflow");
        }
        if (!io_mul_u64(buf_bytes, (uint64_t)spec->frames, &expected_size)) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "nv12 total size overflow");
        }
        if (buf_bytes == 0u || buf_bytes > (uint64_t)(size_t)-1) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "nv12 frame size is too large");
        }
        stride_y = spec->stride_y;
        stride_uv = spec->stride_uv;
        frame_count = spec->frames;
        range = spec->range;
        matrix = spec->matrix;
        raster_offset = 0u;
    } else if (format == ISP_EVAL_PIX_RGB24) {
        uint64_t stride64;

        if (spec->width == 0u || spec->height == 0u) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "ppm width and height must be >= 1");
        }
        if (spec->frames != 1u) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "ppm frames must be 1");
        }
        if (spec->width > UINT32_MAX / 3u) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "ppm width overflows stride");
        }
        stride64 = (uint64_t)spec->width * 3u;
        if (spec->stride_y != 0u && (uint64_t)spec->stride_y != stride64) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "ppm stride_y must be width*3");
        }
        if (spec->stride_uv != 0u) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "ppm stride_uv must be 0");
        }
        if (spec->range != ISP_EVAL_RANGE_UNKNOWN && spec->range != ISP_EVAL_RANGE_FULL) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "ppm range must be full");
        }
        if (spec->matrix != ISP_EVAL_MATRIX_UNKNOWN && spec->matrix != ISP_EVAL_MATRIX_RGB) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "ppm matrix must be rgb");
        }
        if (!io_mul_u64(stride64, (uint64_t)spec->height, &buf_bytes)) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "ppm raster size overflow");
        }
        if (buf_bytes == 0u || buf_bytes > (uint64_t)(size_t)-1) {
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "ppm raster size is too large");
        }
        stride_y = (uint32_t)stride64;
        stride_uv = 0u;
        frame_count = 1u;
        range = ISP_EVAL_RANGE_FULL;
        matrix = ISP_EVAL_MATRIX_RGB;
        raster_offset = 0u;
    } else {
        return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "unsupported source pixel format");
    }

    fp = fopen(spec->path, "rb");
    if (fp == NULL) {
        char message[ISP_EVAL_REASON_MAX];

        (void)snprintf(message, sizeof(message), "cannot open source file '%s'", spec->path);
        return isp_eval_error_set(err, ISP_EVAL_ERR_IO, message);
    }
    if (!get_file_size(fp, &actual_size, err)) {
        st = err != NULL ? err->status : ISP_EVAL_ERR_IO;
        goto fail;
    }

    if (format == ISP_EVAL_PIX_NV12) {
        if (actual_size != expected_size) {
            st = size_mismatch_error(err, "nv12", expected_size, actual_size);
            goto fail;
        }
    } else {
        uint32_t file_w = 0u;
        uint32_t file_h = 0u;
        uint64_t header_len = 0u;

        if (!seek_to(fp, 0u, err)) {
            st = err != NULL ? err->status : ISP_EVAL_ERR_IO;
            goto fail;
        }
        st = parse_ppm_header(fp, &file_w, &file_h, &header_len, err);
        if (st != ISP_EVAL_OK) {
            goto fail;
        }
        if (file_w != spec->width || file_h != spec->height) {
            char message[ISP_EVAL_REASON_MAX];

            (void)snprintf(message, sizeof(message), "ppm dimensions mismatch: file %lux%lu, manifest %lux%lu",
                           (unsigned long)file_w, (unsigned long)file_h, (unsigned long)spec->width,
                           (unsigned long)spec->height);
            st = isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, message);
            goto fail;
        }
        if (!io_add_u64(header_len, buf_bytes, &expected_size)) {
            st = isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "ppm file size overflow");
            goto fail;
        }
        if (actual_size != expected_size) {
            st = size_mismatch_error(err, "ppm", expected_size, actual_size);
            goto fail;
        }
        raster_offset = header_len;
        /* parse_ppm_header consumed the single separator byte and stopped at raster data. */
    }

    buf = (uint8_t *)malloc((size_t)buf_bytes);
    if (buf == NULL) {
        st = isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory allocating frame buffer");
        goto fail;
    }
    impl = (file_impl *)calloc(1u, sizeof(*impl));
    if (impl == NULL) {
        st = isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory allocating source");
        goto fail;
    }
    source = (isp_eval_source *)calloc(1u, sizeof(*source));
    if (source == NULL) {
        st = isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory allocating source handle");
        goto fail;
    }
    impl->fp = fp;
    impl->buf = buf;
    impl->buf_size = (size_t)buf_bytes;
    impl->format = format;
    impl->width = spec->width;
    impl->height = spec->height;
    impl->frame_count = frame_count;
    impl->range = range;
    impl->matrix = matrix;
    impl->stride_y = stride_y;
    impl->stride_uv = stride_uv;
    impl->raster_offset = raster_offset;
    impl->next_index = 0u;
    if (format == ISP_EVAL_PIX_NV12) {
        if (!seek_to(fp, 0u, err)) {
            st = err != NULL ? err->status : ISP_EVAL_ERR_IO;
            goto fail;
        }
    }
    source->ops = &file_ops;
    source->impl = impl;
    *out_source = source;
    return ISP_EVAL_OK;

fail:
    if (fp != NULL) {
        (void)fclose(fp);
    }
    free(buf);
    free(impl);
    free(source);
    return st;
}
