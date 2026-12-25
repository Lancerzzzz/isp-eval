/*
 * TEST-ONLY temporary file source for tests/report.
 *
 * W2's isp_eval_io library is not merged in this branch yet. The report
 * tests still need real NV12 / PPM files to exercise same-frame crop
 * selection, colour conversion and crop error handling, so this file
 * provides a deliberately small in-memory isp_eval_file_source_open() used
 * only by tests/report when TARGET isp_eval_io does not exist.
 *
 * It is NOT a replacement for W2 and never linked into the report library:
 * tests/report/CMakeLists.txt links the real isp_eval_io automatically as
 * soon as src/io is present (and then does not compile this file). It only
 * reads the handful of contract-valid test fixtures written by the tests.
 */
#include "isp_eval/source.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct fake_file_source {
    isp_eval_source_info info;
    isp_eval_source_spec spec;
    uint8_t *file_data;
    size_t file_size;
    size_t data_offset;
    size_t frame_bytes;
    uint32_t next_index;
    isp_eval_source_ops ops;
} fake_file_source;

static bool fake_read_file(const char *path, uint8_t **out_data, size_t *out_size)
{
    FILE *f = fopen(path, "rb");
    long length;
    uint8_t *data;

    if (f == NULL) {
        return false;
    }
    if (fseek(f, 0, SEEK_END) != 0) {
        (void)fclose(f);
        return false;
    }
    length = ftell(f);
    if (length < 0 || fseek(f, 0, SEEK_SET) != 0) {
        (void)fclose(f);
        return false;
    }
    data = (uint8_t *)malloc((size_t)length + 1u);
    if (data == NULL) {
        (void)fclose(f);
        return false;
    }
    if (length > 0 && fread(data, 1, (size_t)length, f) != (size_t)length) {
        free(data);
        (void)fclose(f);
        return false;
    }
    if (fclose(f) != 0) {
        free(data);
        return false;
    }
    *out_data = data;
    *out_size = (size_t)length;
    return true;
}

static bool fake_is_space(uint8_t c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

/* Minimal P6 header parser sufficient for the test fixtures. */
static bool fake_parse_ppm_header(const uint8_t *data, size_t size, uint32_t *out_width, uint32_t *out_height,
                                  size_t *out_header_len)
{
    uint32_t values[3];
    size_t pos = 0;
    int index;

    if (size < 2 || data[0] != 'P' || data[1] != '6') {
        return false;
    }
    pos = 2;
    for (index = 0; index < 3; ++index) {
        uint64_t value = 0;
        for (;;) {
            while (pos < size && fake_is_space(data[pos])) {
                ++pos;
            }
            if (pos < size && data[pos] == '#') {
                while (pos < size && data[pos] != '\n') {
                    ++pos;
                }
                continue;
            }
            break;
        }
        if (pos >= size || data[pos] < '0' || data[pos] > '9') {
            return false;
        }
        while (pos < size && data[pos] >= '0' && data[pos] <= '9') {
            value = value * 10u + (uint64_t)(data[pos] - '0');
            if (value > 0xFFFFFFFFull) {
                return false;
            }
            ++pos;
        }
        values[index] = (uint32_t)value;
    }
    if (values[0] == 0 || values[1] == 0 || values[2] != 255u) {
        return false;
    }
    if (pos >= size || !fake_is_space(data[pos])) {
        return false;
    }
    ++pos; /* exactly one separator byte after maxval */
    *out_width = values[0];
    *out_height = values[1];
    *out_header_len = pos;
    return true;
}

static isp_eval_status fake_info(const isp_eval_source *source, isp_eval_source_info *out_info, isp_eval_error *err)
{
    const fake_file_source *fs = (const fake_file_source *)source->impl;

    (void)err;
    *out_info = fs->info;
    return ISP_EVAL_OK;
}

static isp_eval_status fake_reset(isp_eval_source *source, isp_eval_error *err)
{
    fake_file_source *fs = (fake_file_source *)source->impl;

    (void)err;
    fs->next_index = 0;
    return ISP_EVAL_OK;
}

static isp_eval_status fake_next(isp_eval_source *source, isp_eval_frame_view *out_frame, isp_eval_error *err)
{
    fake_file_source *fs = (fake_file_source *)source->impl;
    uint8_t *frame;

    (void)err;
    if (fs->next_index >= fs->info.frame_count) {
        return ISP_EVAL_EOF;
    }
    frame = fs->file_data + fs->data_offset + (size_t)fs->next_index * fs->frame_bytes;
    out_frame->format = fs->info.format;
    out_frame->width = fs->info.width;
    out_frame->height = fs->info.height;
    out_frame->range = fs->info.range;
    out_frame->matrix = fs->info.matrix;
    if (fs->info.format == ISP_EVAL_PIX_NV12) {
        out_frame->data[0] = frame;
        out_frame->data[1] = frame + (size_t)fs->spec.stride_y * (size_t)fs->spec.height;
        out_frame->stride[0] = fs->spec.stride_y;
        out_frame->stride[1] = fs->spec.stride_uv;
    } else {
        out_frame->data[0] = frame;
        out_frame->data[1] = NULL;
        out_frame->stride[0] = fs->spec.width * 3u;
        out_frame->stride[1] = 0;
    }
    ++fs->next_index;
    return ISP_EVAL_OK;
}

static void fake_close(isp_eval_source *source)
{
    if (source != NULL) {
        fake_file_source *fs = (fake_file_source *)source->impl;
        if (fs != NULL) {
            free(fs->file_data);
            free(fs);
        }
        free(source);
    }
}

isp_eval_status isp_eval_file_source_open(const isp_eval_source_spec *spec, isp_eval_source **out_source,
                                          isp_eval_error *err)
{
    fake_file_source *fs;
    isp_eval_source *source;
    uint8_t *data = NULL;
    size_t size = 0;
    size_t frame_bytes = 0;
    size_t data_offset = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    uint64_t expected_bytes;
    isp_eval_source_info info;

    if (out_source != NULL) {
        *out_source = NULL;
    }
    if (spec == NULL || out_source == NULL) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "spec or out_source is null");
    }
    memset(&info, 0, sizeof(info));
    if (spec->path[0] == '\0') {
        return isp_eval_error_set(err, ISP_EVAL_ERR_INVALID_ARG, "source path is empty");
    }
    if (!fake_read_file(spec->path, &data, &size)) {
        return isp_eval_error_set(err, ISP_EVAL_ERR_IO, "cannot open source file");
    }

    if (spec->format == ISP_EVAL_PIX_NV12) {
        uint64_t frame_bytes64;
        if (spec->width < 2 || spec->height < 2 || (spec->width % 2u) != 0 || (spec->height % 2u) != 0 ||
            spec->frames == 0 || spec->stride_y < spec->width || spec->stride_uv < spec->width ||
            (spec->stride_uv % 2u) != 0 ||
            (spec->range != ISP_EVAL_RANGE_LIMITED && spec->range != ISP_EVAL_RANGE_FULL) ||
            (spec->matrix != ISP_EVAL_MATRIX_BT601 && spec->matrix != ISP_EVAL_MATRIX_BT709)) {
            free(data);
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "invalid nv12 source spec");
        }
        frame_bytes64 = (uint64_t)spec->stride_y * (uint64_t)spec->height +
                        (uint64_t)spec->stride_uv * (uint64_t)(spec->height / 2u);
        expected_bytes = frame_bytes64 * (uint64_t)spec->frames;
        if (expected_bytes != (uint64_t)size) {
            free(data);
            return isp_eval_error_set(err, ISP_EVAL_ERR_IO, "nv12 file size does not match spec");
        }
        frame_bytes = (size_t)frame_bytes64;
        data_offset = 0;
        info.format = ISP_EVAL_PIX_NV12;
        info.width = spec->width;
        info.height = spec->height;
        info.frame_count = spec->frames;
        info.range = spec->range;
        info.matrix = spec->matrix;
    } else if (spec->format == ISP_EVAL_PIX_RGB24) {
        size_t header_len = 0;
        uint64_t payload;
        if (spec->width == 0 || spec->height == 0 || spec->frames != 1) {
            free(data);
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "invalid ppm source spec");
        }
        if (!fake_parse_ppm_header(data, size, &width, &height, &header_len) || width != spec->width ||
            height != spec->height) {
            free(data);
            return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "invalid ppm header or dimensions");
        }
        payload = (uint64_t)width * (uint64_t)height * 3u;
        if (payload != (uint64_t)(size - header_len)) {
            free(data);
            return isp_eval_error_set(err, ISP_EVAL_ERR_IO, "ppm file size does not match header");
        }
        frame_bytes = (size_t)payload;
        data_offset = header_len;
        info.format = ISP_EVAL_PIX_RGB24;
        info.width = width;
        info.height = height;
        info.frame_count = 1;
        info.range = ISP_EVAL_RANGE_FULL;
        info.matrix = ISP_EVAL_MATRIX_RGB;
    } else {
        free(data);
        return isp_eval_error_set(err, ISP_EVAL_ERR_FORMAT, "unsupported pixel format");
    }

    fs = (fake_file_source *)calloc(1, sizeof(*fs));
    if (fs == NULL) {
        free(data);
        return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory");
    }
    source = (isp_eval_source *)malloc(sizeof(*source));
    if (source == NULL) {
        free(data);
        free(fs);
        return isp_eval_error_set(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory");
    }
    fs->info = info;
    fs->spec = *spec;
    fs->spec.width = width != 0 ? width : spec->width;
    fs->spec.height = height != 0 ? height : spec->height;
    fs->file_data = data;
    fs->file_size = size;
    fs->data_offset = data_offset;
    fs->frame_bytes = frame_bytes;
    fs->next_index = 0;
    fs->ops.info = fake_info;
    fs->ops.reset = fake_reset;
    fs->ops.next = fake_next;
    fs->ops.close = fake_close;
    source->ops = &fs->ops;
    source->impl = fs;
    *out_source = source;
    return ISP_EVAL_OK;
}
