#include "test_io_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef ISP_EVAL_IO_SOURCE_TMP
#error "ISP_EVAL_IO_SOURCE_TMP must be defined by CMake"
#endif

static void tmp_file(char *out, size_t cap, const char *rel)
{
    test_join_path(out, cap, ISP_EVAL_IO_SOURCE_TMP, rel);
}

static void make_nv12_spec(isp_eval_source_spec *spec, const char *path, uint32_t w, uint32_t h, uint32_t frames,
                           uint32_t sy, uint32_t suv, isp_eval_yuv_range range, isp_eval_yuv_matrix matrix)
{
    memset(spec, 0, sizeof(*spec));
    (void)snprintf(spec->path, sizeof(spec->path), "%s", path);
    spec->format = ISP_EVAL_PIX_NV12;
    spec->width = w;
    spec->height = h;
    spec->frames = frames;
    spec->stride_y = sy;
    spec->stride_uv = suv;
    spec->range = range;
    spec->matrix = matrix;
}

static void make_ppm_spec(isp_eval_source_spec *spec, const char *path, uint32_t w, uint32_t h)
{
    memset(spec, 0, sizeof(*spec));
    (void)snprintf(spec->path, sizeof(spec->path), "%s", path);
    spec->format = ISP_EVAL_PIX_RGB24;
    spec->width = w;
    spec->height = h;
    spec->frames = 1u;
}

static void write_nv12_file(const char *path, uint32_t width, uint32_t height, uint32_t frames, uint32_t sy,
                            uint32_t suv, int arm_bias, int truncate_bytes, int extra_bytes)
{
    size_t frame_bytes = (size_t)sy * (size_t)height + (size_t)suv * (size_t)(height / 2u);
    size_t total = frame_bytes * (size_t)frames;
    uint8_t *data = (uint8_t *)malloc(total > 0u ? total : 1u);
    uint8_t *written;
    size_t written_len;
    uint32_t f;

    if (data == NULL) {
        CHECK(data != NULL);
        return;
    }
    for (f = 0; f < frames; ++f) {
        test_make_nv12_frame(data + (size_t)f * frame_bytes, width, height, sy, suv, f, arm_bias, 0xEEu, 0xDDu);
    }
    if (truncate_bytes > 0 && (size_t)truncate_bytes <= total) {
        written_len = total - (size_t)truncate_bytes;
    } else {
        written_len = total;
    }
    written = (uint8_t *)malloc(written_len + (size_t)(extra_bytes > 0 ? extra_bytes : 0) + 1u);
    if (written == NULL) {
        free(data);
        CHECK(written != NULL);
        return;
    }
    memcpy(written, data, written_len);
    if (extra_bytes > 0) {
        memset(written + written_len, 0x5Au, (size_t)extra_bytes);
    }
    CHECK(test_write_bytes(path, written, written_len + (size_t)(extra_bytes > 0 ? extra_bytes : 0)));
    free(written);
    free(data);
}

static void write_ppm_file(const char *path, const char *header, const uint8_t *raster, size_t raster_len)
{
    CHECK(test_write_parts(path, header, strlen(header), raster, raster_len));
}

static void expect_open_fail(const char *label, const isp_eval_source_spec *spec, isp_eval_status expected_status,
                             const char *substr)
{
    isp_eval_source dummy;
    isp_eval_source *out = &dummy;
    isp_eval_error err;
    isp_eval_status st;

    isp_eval_error_clear(&err);
    st = isp_eval_file_source_open(spec, &out, &err);
    ++g_checks;
    if (st == ISP_EVAL_OK || out != NULL) {
        ++g_failures;
        fprintf(stderr, "FAIL [%s]: expected failure and NULL out, got status=%d out=%p\n", label, (int)st,
                (void *)out);
    }
    if (st == ISP_EVAL_OK && out != NULL) {
        isp_eval_source_close(out);
    }
    if (expected_status != ISP_EVAL_OK) {
        ++g_checks;
        if (st != expected_status) {
            ++g_failures;
            fprintf(stderr, "FAIL [%s]: expected status %d, got %d (%s)\n", label, (int)expected_status, (int)st,
                    err.message);
        }
    }
    if (substr != NULL) {
        ++g_checks;
        if (strstr(err.message, substr) == NULL) {
            ++g_failures;
            fprintf(stderr, "FAIL [%s]: expected \"%s\" in \"%s\"\n", label, substr, err.message);
        }
    }
}

static void test_nv12_source(void)
{
    char path[1024];
    uint8_t expected_y;
    uint8_t expected_u;
    uint8_t expected_v;
    isp_eval_source_spec spec;
    isp_eval_source *src = NULL;
    isp_eval_source_info info;
    isp_eval_frame_view frame;
    isp_eval_error err;
    uint32_t f;
    uint32_t x;
    uint32_t y;

    tmp_file(path, sizeof(path), "nv12_ok.nv12");
    write_nv12_file(path, 4u, 4u, 3u, 8u, 6u, 0, 0, 0);
    make_nv12_spec(&spec, path, 4u, 4u, 3u, 8u, 6u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_file_source_open(&spec, &src, &err) == ISP_EVAL_OK);
    CHECK(src != NULL);
    if (src == NULL) {
        return;
    }
    CHECK(isp_eval_source_get_info(src, &info, &err) == ISP_EVAL_OK);
    CHECK(info.format == ISP_EVAL_PIX_NV12);
    CHECK(info.width == 4u && info.height == 4u && info.frame_count == 3u);
    CHECK(info.range == ISP_EVAL_RANGE_LIMITED && info.matrix == ISP_EVAL_MATRIX_BT709);

    for (f = 0; f < 3u; ++f) {
        CHECK(isp_eval_source_next(src, &frame, &err) == ISP_EVAL_OK);
        CHECK(frame.format == ISP_EVAL_PIX_NV12);
        CHECK(frame.width == 4u && frame.height == 4u);
        CHECK(frame.data[0] != NULL && frame.data[1] != NULL);
        CHECK(frame.data[1] == frame.data[0] + 32u);
        CHECK(frame.stride[0] == 8u && frame.stride[1] == 6u);
        CHECK(frame.range == ISP_EVAL_RANGE_LIMITED && frame.matrix == ISP_EVAL_MATRIX_BT709);
        CHECK(isp_eval_frame_validate(&frame, &err) == ISP_EVAL_OK);
        for (y = 0; y < 4u; ++y) {
            for (x = 0; x < 4u; ++x) {
                expected_y = (uint8_t)((f * 7u + y * 4u + x) & 0xFFu);
                CHECK(frame.data[0][(size_t)y * 8u + x] == expected_y);
            }
            for (x = 4u; x < 8u; ++x) {
                CHECK(frame.data[0][(size_t)y * 8u + x] == 0xEEu);
            }
        }
        for (y = 0; y < 2u; ++y) {
            for (x = 0; x < 2u; ++x) {
                expected_u = (uint8_t)((f * 3u + y * 2u + x) & 0xFFu);
                expected_v = (uint8_t)((128 + (int)(f * 5u) - (int)(y + x)) & 0xFF);
                CHECK(frame.data[1][(size_t)y * 6u + (size_t)x * 2u] == expected_u);
                CHECK(frame.data[1][(size_t)y * 6u + (size_t)x * 2u + 1u] == expected_v);
            }
            CHECK(frame.data[1][(size_t)y * 6u + 4u] == 0xDDu);
            CHECK(frame.data[1][(size_t)y * 6u + 5u] == 0xDDu);
        }
    }
    CHECK(isp_eval_source_next(src, &frame, &err) == ISP_EVAL_EOF);
    CHECK(isp_eval_source_next(src, &frame, &err) == ISP_EVAL_EOF);

    CHECK(isp_eval_source_reset(src, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_source_next(src, &frame, &err) == ISP_EVAL_OK);
    CHECK(frame.data[0][0] == 0u);
    CHECK(isp_eval_source_reset(src, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_source_reset(src, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_source_next(src, &frame, &err) == ISP_EVAL_OK);
    CHECK(frame.data[0][0] == 0u);
    CHECK(frame.data[0][8 + 1] == 5u);
    isp_eval_source_close(src);

    /* Repeated open/read/close cycles and two simultaneous sources. */
    {
        int i;

        for (i = 0; i < 25; ++i) {
            isp_eval_source *a = NULL;
            isp_eval_source *b = NULL;
            isp_eval_frame_view fa;
            isp_eval_frame_view fb;

            isp_eval_error_clear(&err);
            CHECK(isp_eval_file_source_open(&spec, &a, &err) == ISP_EVAL_OK);
            CHECK(isp_eval_file_source_open(&spec, &b, &err) == ISP_EVAL_OK);
            if (a != NULL && b != NULL) {
                CHECK(isp_eval_source_next(a, &fa, &err) == ISP_EVAL_OK);
                CHECK(isp_eval_source_next(b, &fb, &err) == ISP_EVAL_OK);
                CHECK(fa.data[0][0] == fb.data[0][0]);
                CHECK(isp_eval_source_reset(a, &err) == ISP_EVAL_OK);
                CHECK(isp_eval_source_next(a, &fa, &err) == ISP_EVAL_OK);
                CHECK(fa.data[0][0] == 0u);
            }
            isp_eval_source_close(a);
            isp_eval_source_close(b);
        }
    }
}

static void test_nv12_errors(void)
{
    char path[1024];
    char missing[1024];
    isp_eval_source_spec spec;
    isp_eval_source *out;
    isp_eval_error err;

    tmp_file(missing, sizeof(missing), "no_such_file.nv12");
    make_nv12_spec(&spec, missing, 4u, 4u, 1u, 4u, 4u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    expect_open_fail("nv12 missing file", &spec, ISP_EVAL_ERR_IO, "cannot open");

    tmp_file(path, sizeof(path), "nv12_ok.nv12");
    make_nv12_spec(&spec, path, 4u, 4u, 3u, 8u, 6u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    spec.frames = 2u;
    expect_open_fail("nv12 wrong frame count fewer", &spec, ISP_EVAL_ERR_FORMAT, "size mismatch");
    spec.frames = 4u;
    expect_open_fail("nv12 wrong frame count more", &spec, ISP_EVAL_ERR_FORMAT, "size mismatch");

    tmp_file(path, sizeof(path), "nv12_truncated.nv12");
    write_nv12_file(path, 4u, 4u, 3u, 8u, 6u, 0, 1, 0);
    make_nv12_spec(&spec, path, 4u, 4u, 3u, 8u, 6u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    expect_open_fail("nv12 truncated file", &spec, ISP_EVAL_ERR_FORMAT, "size mismatch");

    tmp_file(path, sizeof(path), "nv12_extra.nv12");
    write_nv12_file(path, 4u, 4u, 3u, 8u, 6u, 0, 0, 1);
    make_nv12_spec(&spec, path, 4u, 4u, 3u, 8u, 6u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    expect_open_fail("nv12 extra byte file", &spec, ISP_EVAL_ERR_FORMAT, "size mismatch");

    tmp_file(path, sizeof(path), "nv12_ok.nv12");
    make_nv12_spec(&spec, path, 3u, 4u, 3u, 8u, 6u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    expect_open_fail("nv12 odd width", &spec, ISP_EVAL_ERR_FORMAT, "even");
    make_nv12_spec(&spec, path, 4u, 3u, 3u, 8u, 6u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    expect_open_fail("nv12 odd height", &spec, ISP_EVAL_ERR_FORMAT, "even");
    make_nv12_spec(&spec, path, 0u, 4u, 3u, 8u, 6u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    expect_open_fail("nv12 width zero", &spec, ISP_EVAL_ERR_FORMAT, "even");
    make_nv12_spec(&spec, path, 4u, 0u, 3u, 8u, 6u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    expect_open_fail("nv12 height zero", &spec, ISP_EVAL_ERR_FORMAT, "even");
    make_nv12_spec(&spec, path, 4u, 4u, 0u, 8u, 6u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    expect_open_fail("nv12 frames zero", &spec, ISP_EVAL_ERR_FORMAT, "frames");
    make_nv12_spec(&spec, path, 4u, 4u, 3u, 2u, 6u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    expect_open_fail("nv12 stride_y small", &spec, ISP_EVAL_ERR_FORMAT, "stride_y");
    make_nv12_spec(&spec, path, 4u, 4u, 3u, 8u, 2u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    expect_open_fail("nv12 stride_uv small", &spec, ISP_EVAL_ERR_FORMAT, "stride_uv");
    make_nv12_spec(&spec, path, 4u, 4u, 3u, 8u, 5u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709);
    expect_open_fail("nv12 stride_uv odd", &spec, ISP_EVAL_ERR_FORMAT, "stride_uv");
    make_nv12_spec(&spec, path, 4u, 4u, 3u, 8u, 6u, ISP_EVAL_RANGE_UNKNOWN, ISP_EVAL_MATRIX_BT709);
    expect_open_fail("nv12 range unknown", &spec, ISP_EVAL_ERR_FORMAT, "range");
    make_nv12_spec(&spec, path, 4u, 4u, 3u, 8u, 6u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_RGB);
    expect_open_fail("nv12 matrix rgb", &spec, ISP_EVAL_ERR_FORMAT, "matrix");
    make_nv12_spec(&spec, path, 4u, 4u, 3u, 8u, 6u, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_UNKNOWN);
    expect_open_fail("nv12 matrix unknown", &spec, ISP_EVAL_ERR_FORMAT, "matrix");

    make_nv12_spec(&spec, path, 4294967294u, 4294967294u, 1u, 4294967294u, 4294967294u, ISP_EVAL_RANGE_LIMITED,
                   ISP_EVAL_MATRIX_BT709);
    expect_open_fail("nv12 frame size overflow", &spec, ISP_EVAL_ERR_FORMAT, "overflow");
    make_nv12_spec(&spec, path, 65536u, 65536u, 4294967295u, 65536u, 65536u, ISP_EVAL_RANGE_FULL,
                   ISP_EVAL_MATRIX_BT601);
    expect_open_fail("nv12 total size overflow", &spec, ISP_EVAL_ERR_FORMAT, "overflow");

    make_nv12_spec(&spec, path, 4u, 4u, 1u, 4u, 4u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    spec.path[0] = '\0';
    expect_open_fail("empty source path", &spec, ISP_EVAL_ERR_INVALID_ARG, "path");
    memset(spec.path, 'A', sizeof(spec.path));
    expect_open_fail("unterminated source path", &spec, ISP_EVAL_ERR_INVALID_ARG, "path");
    make_nv12_spec(&spec, path, 4u, 4u, 1u, 4u, 4u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    spec.format = ISP_EVAL_PIX_UNKNOWN;
    expect_open_fail("unknown format", &spec, ISP_EVAL_ERR_FORMAT, "format");

    isp_eval_error_clear(&err);
    out = NULL;
    CHECK(isp_eval_file_source_open(NULL, &out, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(out == NULL);
    make_nv12_spec(&spec, path, 4u, 4u, 1u, 4u, 4u, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    CHECK(isp_eval_file_source_open(&spec, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
}

static void test_ppm_source(void)
{
    char path[1024];
    isp_eval_source_spec spec;
    isp_eval_source *src = NULL;
    isp_eval_source_info info;
    isp_eval_frame_view frame;
    isp_eval_error err;
    uint8_t raster[36];
    uint8_t small[6];
    uint32_t i;

    for (i = 0; i < sizeof(raster); ++i) {
        raster[i] = (uint8_t)(i * 3u + 1u);
    }
    tmp_file(path, sizeof(path), "valid_comment.ppm");
    write_ppm_file(path, "P6\n# comment line\n# second\n4 3\n255\n", raster, sizeof(raster));
    make_ppm_spec(&spec, path, 4u, 3u);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_file_source_open(&spec, &src, &err) == ISP_EVAL_OK);
    CHECK(src != NULL);
    if (src == NULL) {
        return;
    }
    CHECK(isp_eval_source_get_info(src, &info, &err) == ISP_EVAL_OK);
    CHECK(info.format == ISP_EVAL_PIX_RGB24);
    CHECK(info.width == 4u && info.height == 3u && info.frame_count == 1u);
    CHECK(info.range == ISP_EVAL_RANGE_FULL && info.matrix == ISP_EVAL_MATRIX_RGB);
    CHECK(isp_eval_source_next(src, &frame, &err) == ISP_EVAL_OK);
    CHECK(frame.format == ISP_EVAL_PIX_RGB24);
    CHECK(frame.width == 4u && frame.height == 3u);
    CHECK(frame.data[0] != NULL && frame.data[1] == NULL);
    CHECK(frame.stride[0] == 12u && frame.stride[1] == 0u);
    CHECK(frame.range == ISP_EVAL_RANGE_FULL && frame.matrix == ISP_EVAL_MATRIX_RGB);
    CHECK(memcmp(frame.data[0], raster, sizeof(raster)) == 0);
    CHECK(isp_eval_frame_validate(&frame, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_source_next(src, &frame, &err) == ISP_EVAL_EOF);
    CHECK(isp_eval_source_reset(src, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_source_next(src, &frame, &err) == ISP_EVAL_OK);
    CHECK(memcmp(frame.data[0], raster, sizeof(raster)) == 0);
    CHECK(isp_eval_source_next(src, &frame, &err) == ISP_EVAL_EOF);
    isp_eval_source_close(src);

    /* First raster byte is a newline, proving no whitespace is skipped after maxval. */
    {
        static const uint8_t nl_pixels[6] = {0x0A, 0x20, 0x23, 0x20, 0x0A, 0x00};

        tmp_file(path, sizeof(path), "first_newline.ppm");
        write_ppm_file(path, "P6\n2 1\n255\n", nl_pixels, sizeof(nl_pixels));
        make_ppm_spec(&spec, path, 2u, 1u);
        src = NULL;
        CHECK(isp_eval_file_source_open(&spec, &src, &err) == ISP_EVAL_OK);
        if (src != NULL) {
            CHECK(isp_eval_source_next(src, &frame, &err) == ISP_EVAL_OK);
            CHECK(memcmp(frame.data[0], nl_pixels, sizeof(nl_pixels)) == 0);
            CHECK(frame.stride[0] == 6u);
            isp_eval_source_close(src);
        }
    }

    /* First raster byte is a space. */
    {
        static const uint8_t sp_pixels[6] = {0x20, 0x0A, 0x09, 0x0A, 0x0D, 0x20};

        tmp_file(path, sizeof(path), "first_space.ppm");
        write_ppm_file(path, "P6 2 1 255 ", sp_pixels, sizeof(sp_pixels));
        make_ppm_spec(&spec, path, 2u, 1u);
        src = NULL;
        CHECK(isp_eval_file_source_open(&spec, &src, &err) == ISP_EVAL_OK);
        if (src != NULL) {
            CHECK(isp_eval_source_next(src, &frame, &err) == ISP_EVAL_OK);
            CHECK(memcmp(frame.data[0], sp_pixels, sizeof(sp_pixels)) == 0);
            isp_eval_source_close(src);
        }
    }

    /* CRLF header, comments and tabs, including a comment after a dimension token. */
    for (i = 0; i < sizeof(small); ++i) {
        small[i] = (uint8_t)(0x80u + i);
    }
    tmp_file(path, sizeof(path), "header_crlf.ppm");
    write_ppm_file(path, "P6\r\n# c\r\n2#after width\n1\t\r\n255\t", small, sizeof(small));
    make_ppm_spec(&spec, path, 2u, 1u);
    src = NULL;
    CHECK(isp_eval_file_source_open(&spec, &src, &err) == ISP_EVAL_OK);
    if (src != NULL) {
        CHECK(isp_eval_source_next(src, &frame, &err) == ISP_EVAL_OK);
        CHECK(memcmp(frame.data[0], small, sizeof(small)) == 0);
        isp_eval_source_close(src);
    }
}

static void test_ppm_errors(void)
{
    char path[1024];
    char missing[1024];
    uint8_t raster[36];
    isp_eval_source_spec spec;
    isp_eval_error err;
    uint32_t i;

    for (i = 0; i < sizeof(raster); ++i) {
        raster[i] = (uint8_t)i;
    }
    tmp_file(missing, sizeof(missing), "no_such_file.ppm");
    make_ppm_spec(&spec, missing, 2u, 1u);
    expect_open_fail("ppm missing file", &spec, ISP_EVAL_ERR_IO, "cannot open");

    tmp_file(path, sizeof(path), "bad.ppm");

    write_ppm_file(path, "P3\n2 1\n255\n", raster, 6u);
    make_ppm_spec(&spec, path, 2u, 1u);
    expect_open_fail("ppm P3 magic", &spec, ISP_EVAL_ERR_FORMAT, "magic");

    write_ppm_file(path, "P5\n2 1\n255\n", raster, 6u);
    expect_open_fail("ppm P5 magic", &spec, ISP_EVAL_ERR_FORMAT, "magic");

    write_ppm_file(path, "P2\n2 1\n255\n", raster, 6u);
    expect_open_fail("ppm P2 magic", &spec, ISP_EVAL_ERR_FORMAT, "magic");

    write_ppm_file(path, "P60 2 1 255 ", raster, 6u);
    expect_open_fail("ppm magic suffix", &spec, ISP_EVAL_ERR_FORMAT, "after ppm magic");

    write_ppm_file(path, "\nP6\n2 1\n255\n", raster, 6u);
    expect_open_fail("ppm leading whitespace", &spec, ISP_EVAL_ERR_FORMAT, "magic");

    write_ppm_file(path, "P6\n2 1\n254\n", raster, 6u);
    expect_open_fail("ppm maxval 254", &spec, ISP_EVAL_ERR_FORMAT, "maxval");

    write_ppm_file(path, "P6\n2 1\n65535 ", raster, 6u);
    expect_open_fail("ppm maxval 65535", &spec, ISP_EVAL_ERR_FORMAT, "maxval");

    write_ppm_file(path, "P6\n2 1\n255\n", raster, 6u);
    make_ppm_spec(&spec, path, 4u, 2u);
    expect_open_fail("ppm dimension mismatch", &spec, ISP_EVAL_ERR_FORMAT, "dimensions mismatch");
    make_ppm_spec(&spec, path, 2u, 1u);

    write_ppm_file(path, "P6\n2 1\n", NULL, 0u);
    expect_open_fail("ppm truncated header", &spec, ISP_EVAL_ERR_FORMAT, "truncated");

    write_ppm_file(path, "P6\n2 1\n255", NULL, 0u);
    expect_open_fail("ppm missing separator", &spec, ISP_EVAL_ERR_FORMAT, "maxval");

    write_ppm_file(path, "P6", NULL, 0u);
    expect_open_fail("ppm magic truncated", &spec, ISP_EVAL_ERR_FORMAT, "truncated");

    write_ppm_file(path, "P6\n2 1\n255x", raster, 6u);
    expect_open_fail("ppm bad maxval separator", &spec, ISP_EVAL_ERR_FORMAT, "whitespace");

    write_ppm_file(path, "P6\n-2 1\n255\n", raster, 6u);
    expect_open_fail("ppm negative dimension", &spec, ISP_EVAL_ERR_FORMAT, "token");

    write_ppm_file(path, "P6\nx 1\n255\n", raster, 6u);
    expect_open_fail("ppm non-digit dimension", &spec, ISP_EVAL_ERR_FORMAT, "token");

    write_ppm_file(path, "P6\n4294967296 1\n255\n", raster, 6u);
    expect_open_fail("ppm dimension overflow", &spec, ISP_EVAL_ERR_FORMAT, "out of range");

    write_ppm_file(path, "P6\n2 x\n255\n", raster, 6u);
    expect_open_fail("ppm second token invalid", &spec, ISP_EVAL_ERR_FORMAT, "token");

    write_ppm_file(path, "P6\n#unterminated comment", raster, 6u);
    expect_open_fail("ppm unterminated comment", &spec, ISP_EVAL_ERR_FORMAT, "truncated");

    write_ppm_file(path, "P6\n2 1\n255\n", raster, 5u);
    expect_open_fail("ppm truncated raster", &spec, ISP_EVAL_ERR_FORMAT, "size mismatch");

    write_ppm_file(path, "P6\n2 1\n255\n", raster, 7u);
    expect_open_fail("ppm extra raster byte", &spec, ISP_EVAL_ERR_FORMAT, "size mismatch");

    {
        static const char *const HEADER = "P6\n2 1\n255\n";
        uint8_t extra_sep[18];

        memcpy(extra_sep, HEADER, 11u);
        extra_sep[11] = '\n';
        memcpy(extra_sep + 12, raster, 6u);
        CHECK(test_write_bytes(path, extra_sep, sizeof(extra_sep)));
        expect_open_fail("ppm extra separator before raster", &spec, ISP_EVAL_ERR_FORMAT, "size mismatch");
    }

    tmp_file(path, sizeof(path), "valid_comment.ppm");
    make_ppm_spec(&spec, path, 2u, 1u);
    spec.frames = 2u;
    expect_open_fail("ppm spec frames 2", &spec, ISP_EVAL_ERR_FORMAT, "frames");
    spec.frames = 1u;
    spec.width = 0u;
    expect_open_fail("ppm spec width 0", &spec, ISP_EVAL_ERR_FORMAT, "width");
    spec.width = 1431655766u;
    expect_open_fail("ppm spec width overflow", &spec, ISP_EVAL_ERR_FORMAT, "overflow");
    spec.width = 2u;
    spec.height = 0u;
    expect_open_fail("ppm spec height 0", &spec, ISP_EVAL_ERR_FORMAT, "height");
    make_ppm_spec(&spec, path, 2u, 1u);
    spec.stride_y = 7u;
    expect_open_fail("ppm spec wrong stride_y", &spec, ISP_EVAL_ERR_FORMAT, "stride_y");
    make_ppm_spec(&spec, path, 2u, 1u);
    spec.stride_uv = 2u;
    expect_open_fail("ppm spec wrong stride_uv", &spec, ISP_EVAL_ERR_FORMAT, "stride_uv");
    make_ppm_spec(&spec, path, 2u, 1u);
    spec.range = ISP_EVAL_RANGE_LIMITED;
    expect_open_fail("ppm spec wrong range", &spec, ISP_EVAL_ERR_FORMAT, "range");
    make_ppm_spec(&spec, path, 2u, 1u);
    spec.matrix = ISP_EVAL_MATRIX_BT601;
    expect_open_fail("ppm spec wrong matrix", &spec, ISP_EVAL_ERR_FORMAT, "matrix");
    make_ppm_spec(&spec, path, 4u, 3u);
    spec.stride_y = 12u;
    spec.stride_uv = 0u;
    spec.range = ISP_EVAL_RANGE_FULL;
    spec.matrix = ISP_EVAL_MATRIX_RGB;
    {
        isp_eval_source *ok = NULL;

        isp_eval_error_clear(&err);
        CHECK(isp_eval_file_source_open(&spec, &ok, &err) == ISP_EVAL_OK);
        isp_eval_source_close(ok);
    }
}

static const char *const REF_MANIFEST =
    "[manifest]\n"
    "schema = 1\n"
    "provenance = synthetic_selfcheck\n"
    "case_id = refs_case\n"
    "\n"
    "[case]\n"
    "module = ccm\n"
    "scene = refs scene\n"
    "source_id = refs-src\n"
    "source_frames = frame 0\n"
    "exposure_group = single\n"
    "arm_a_config = ccm=identity\n"
    "arm_b_config = ccm=candidate\n"
    "switch_confirmed = yes\n"
    "start_frame = 0\n"
    "frame_count = 1\n"
    "warmup_frames = 0\n"
    "\n"
    "[arm_a]\n"
    "path = media/off.ppm\n"
    "format = ppm\n"
    "width = 4\n"
    "height = 2\n"
    "frames = 1\n"
    "\n"
    "[arm_b]\n"
    "path = media/on.ppm\n"
    "format = ppm\n"
    "width = 4\n"
    "height = 2\n"
    "frames = 1\n"
    "\n"
    "[ref.color_chart]\n"
    "valid = yes\n"
    "path = media/chart.ppm\n"
    "format = ppm\n"
    "width = 8\n"
    "height = 4\n"
    "frames = 1\n"
    "chart_cols = 2\n"
    "chart_rows = 1\n"
    "chart_inset = 1\n"
    "\n"
    "[ref.full_color]\n"
    "valid = yes\n"
    "path = media/full.ppm\n"
    "format = ppm\n"
    "width = 4\n"
    "height = 2\n"
    "frames = 1\n"
    "\n"
    "[ref.dark]\n"
    "valid = no\n"
    "reason = short exposure not captured\n"
    "\n"
    "[roi.chart]\n"
    "x = 0\n"
    "y = 0\n"
    "width = 4\n"
    "height = 2\n"
    "role = primary\n";

static void test_references(void)
{
    char manifest_path[1024];
    char off_path[1024];
    char on_path[1024];
    char chart_path[1024];
    char full_path[1024];
    uint8_t off_raster[24];
    uint8_t on_raster[24];
    uint8_t chart_raster[96];
    uint8_t full_raster[24];
    isp_eval_manifest m;
    isp_eval_source *arm_a = NULL;
    isp_eval_source *arm_b = NULL;
    isp_eval_source *chart = NULL;
    isp_eval_source *full = NULL;
    isp_eval_frame_view frame;
    isp_eval_error err;
    isp_eval_eval_input input;
    char reason[ISP_EVAL_REASON_MAX];
    uint32_t i;

    for (i = 0; i < sizeof(off_raster); ++i) {
        off_raster[i] = (uint8_t)(10u + i);
        on_raster[i] = (uint8_t)(80u + i);
        full_raster[i] = (uint8_t)(40u + i);
    }
    for (i = 0; i < sizeof(chart_raster); ++i) {
        chart_raster[i] = (uint8_t)((i * 5u + 7u) & 0xFFu);
    }

    tmp_file(manifest_path, sizeof(manifest_path), "ref_manifest.ini");
    tmp_file(off_path, sizeof(off_path), "media/off.ppm");
    tmp_file(on_path, sizeof(on_path), "media/on.ppm");
    tmp_file(chart_path, sizeof(chart_path), "media/chart.ppm");
    tmp_file(full_path, sizeof(full_path), "media/full.ppm");

    CHECK(test_write_text(manifest_path, REF_MANIFEST));
    write_ppm_file(off_path, "P6\n4 2\n255\n", off_raster, sizeof(off_raster));
    write_ppm_file(on_path, "P6\n4 2\n255\n", on_raster, sizeof(on_raster));
    write_ppm_file(chart_path, "P6\n8 4\n255\n", chart_raster, sizeof(chart_raster));
    write_ppm_file(full_path, "P6\n4 2\n255\n", full_raster, sizeof(full_raster));

    memset(&m, 0, sizeof(m));
    isp_eval_error_clear(&err);
    if (isp_eval_manifest_load_file(manifest_path, &m, &err) != ISP_EVAL_OK) {
        ++g_checks;
        ++g_failures;
        fprintf(stderr, "FAIL [ref manifest]: %s\n", err.message);
        return;
    }
    CHECK(m.refs[ISP_EVAL_REF_COLOR_CHART].present && m.refs[ISP_EVAL_REF_COLOR_CHART].valid);
    CHECK(m.refs[ISP_EVAL_REF_FULL_COLOR].present && m.refs[ISP_EVAL_REF_FULL_COLOR].valid);
    CHECK(m.refs[ISP_EVAL_REF_DARK].present && !m.refs[ISP_EVAL_REF_DARK].valid);
    CHECK_STR_EQ(m.refs[ISP_EVAL_REF_DARK].invalid_reason, "short exposure not captured");
    CHECK(!m.refs[ISP_EVAL_REF_BRIGHT].present && !m.refs[ISP_EVAL_REF_MOTION].present);
    CHECK_CONTAINS(m.refs[ISP_EVAL_REF_COLOR_CHART].source.path, "/media/chart.ppm");

    CHECK(isp_eval_file_source_open(&m.arm_a, &arm_a, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_file_source_open(&m.arm_b, &arm_b, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_file_source_open(&m.refs[ISP_EVAL_REF_COLOR_CHART].source, &chart, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_file_source_open(&m.refs[ISP_EVAL_REF_FULL_COLOR].source, &full, &err) == ISP_EVAL_OK);
    if (chart != NULL) {
        CHECK(isp_eval_source_reset(chart, &err) == ISP_EVAL_OK);
        CHECK(isp_eval_source_next(chart, &frame, &err) == ISP_EVAL_OK);
        CHECK(frame.format == ISP_EVAL_PIX_RGB24 && frame.width == 8u && frame.height == 4u);
        CHECK(memcmp(frame.data[0], chart_raster, sizeof(chart_raster)) == 0);
    }
    if (full != NULL) {
        CHECK(isp_eval_source_reset(full, &err) == ISP_EVAL_OK);
        CHECK(isp_eval_source_next(full, &frame, &err) == ISP_EVAL_OK);
        CHECK(memcmp(frame.data[0], full_raster, sizeof(full_raster)) == 0);
    }

    memset(&input, 0, sizeof(input));
    input.manifest = &m;
    input.arm_a = arm_a;
    input.arm_b = arm_b;
    input.refs[ISP_EVAL_REF_COLOR_CHART] = chart;
    input.refs[ISP_EVAL_REF_FULL_COLOR] = full;
    CHECK(isp_eval_ref_available(&input, ISP_EVAL_REF_COLOR_CHART, reason, sizeof(reason)));
    CHECK(reason[0] == '\0');
    CHECK(isp_eval_ref_available(&input, ISP_EVAL_REF_FULL_COLOR, reason, sizeof(reason)));
    CHECK(!isp_eval_ref_available(&input, ISP_EVAL_REF_DARK, reason, sizeof(reason)));
    CHECK_CONTAINS(reason, "invalid_reference:dark:");
    CHECK_CONTAINS(reason, "short exposure not captured");
    CHECK(!isp_eval_ref_available(&input, ISP_EVAL_REF_BRIGHT, reason, sizeof(reason)));
    CHECK_STR_EQ(reason, "missing_reference:bright");
    CHECK(!isp_eval_ref_available(&input, ISP_EVAL_REF_MOTION, reason, sizeof(reason)));
    CHECK_STR_EQ(reason, "missing_reference:motion");

    isp_eval_source_close(arm_a);
    isp_eval_source_close(arm_b);
    isp_eval_source_close(chart);
    isp_eval_source_close(full);

    /* Repeated reference open/read/close cycles. */
    for (i = 0; i < 25u; ++i) {
        isp_eval_source *ref = NULL;

        isp_eval_error_clear(&err);
        CHECK(isp_eval_file_source_open(&m.refs[ISP_EVAL_REF_COLOR_CHART].source, &ref, &err) == ISP_EVAL_OK);
        if (ref != NULL) {
            CHECK(isp_eval_source_reset(ref, &err) == ISP_EVAL_OK);
            CHECK(isp_eval_source_next(ref, &frame, &err) == ISP_EVAL_OK);
            CHECK(memcmp(frame.data[0], chart_raster, sizeof(chart_raster)) == 0);
            CHECK(isp_eval_source_next(ref, &frame, &err) == ISP_EVAL_EOF);
        }
        isp_eval_source_close(ref);
    }

    /* Exercise failure cleanup paths repeatedly as well. */
    for (i = 0; i < 20u; ++i) {
        isp_eval_source_spec bad;

        make_ppm_spec(&bad, chart_path, 9u, 4u);
        expect_open_fail("ref dims mismatch loop", &bad, ISP_EVAL_ERR_FORMAT, "dimensions mismatch");
    }
}

int main(void)
{
    test_nv12_source();
    test_nv12_errors();
    test_ppm_source();
    test_ppm_errors();
    test_references();

    if (g_failures != 0) {
        fprintf(stderr, "io source test: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    printf("io source test: %d checks passed\n", g_checks);
    return 0;
}
