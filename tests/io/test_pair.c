#include "test_io_util.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(_WIN32)
#include <direct.h>
#define test_change_dir _chdir
#else
#include <unistd.h>
#define test_change_dir chdir
#endif

#ifndef ISP_EVAL_IO_PAIR_TMP
#error "ISP_EVAL_IO_PAIR_TMP must be defined by CMake"
#endif

static const char *const NV12_MANIFEST =
    "[manifest]\n"
    "schema = 1\n"
    "provenance = synthetic_selfcheck\n"
    "case_id = pair_3dnr\n"
    "\n"
    "[case]\n"
    "module = 3dnr\n"
    "scene = pair scene\n"
    "source_id = pair-src\n"
    "source_frames = frames 0-5\n"
    "exposure_group = single\n"
    "arm_a_config = 3dnr=off\n"
    "arm_b_config = 3dnr=on\n"
    "switch_confirmed = yes\n"
    "start_frame = 1\n"
    "frame_count = 4\n"
    "warmup_frames = 1\n"
    "\n"
    "[arm_a]\n"
    "path = media/off.nv12\n"
    "format = nv12\n"
    "width = 4\n"
    "height = 4\n"
    "frames = 6\n"
    "stride_y = 8\n"
    "stride_uv = 6\n"
    "range = limited\n"
    "matrix = bt709\n"
    "\n"
    "[arm_b]\n"
    "path = media/on.nv12\n"
    "format = nv12\n"
    "width = 4\n"
    "height = 4\n"
    "frames = 6\n"
    "stride_y = 8\n"
    "stride_uv = 6\n"
    "range = limited\n"
    "matrix = bt709\n"
    "\n"
    "[roi.wall]\n"
    "x = 0\n"
    "y = 0\n"
    "width = 2\n"
    "height = 2\n"
    "role = primary\n"
    "\n"
    "[roi.moving]\n"
    "x = 2\n"
    "y = 0\n"
    "width = 2\n"
    "height = 2\n"
    "role = guard\n";

static const char *const PPM_MANIFEST =
    "[manifest]\n"
    "schema = 1\n"
    "provenance = real_device\n"
    "case_id = pair_ccm\n"
    "\n"
    "[case]\n"
    "module = ccm\n"
    "scene = pair chart\n"
    "source_id = pair-ppm\n"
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
    "width = 2\n"
    "height = 2\n"
    "frames = 1\n"
    "\n"
    "[arm_b]\n"
    "path = media/on.ppm\n"
    "format = ppm\n"
    "width = 2\n"
    "height = 2\n"
    "frames = 1\n"
    "\n"
    "[roi.chart]\n"
    "x = 0\n"
    "y = 0\n"
    "width = 2\n"
    "height = 2\n"
    "role = primary\n";

static void tmp_file(char *out, size_t cap, const char *rel)
{
    test_join_path(out, cap, ISP_EVAL_IO_PAIR_TMP, rel);
}

static int replace_inplace(char *buf, size_t cap, const char *find, const char *repl)
{
    char *tmp;
    const char *pos = strstr(buf, find);
    size_t prefix;
    size_t flen;
    size_t rlen;
    size_t total;

    if (pos == NULL) {
        return 0;
    }
    prefix = (size_t)(pos - buf);
    flen = strlen(find);
    rlen = strlen(repl);
    total = prefix + rlen + strlen(pos + flen) + 1u;
    if (total > cap) {
        return 0;
    }
    tmp = (char *)malloc(cap);
    if (tmp == NULL) {
        return 0;
    }
    memcpy(tmp, buf, prefix);
    memcpy(tmp + prefix, repl, rlen);
    memcpy(tmp + prefix + rlen, pos + flen, strlen(pos + flen) + 1u);
    memcpy(buf, tmp, total);
    free(tmp);
    return 1;
}

static void write_nv12_frames(const char *path, uint32_t width, uint32_t height, uint32_t frames, uint32_t sy,
                              uint32_t suv, int arm_bias)
{
    size_t frame_bytes = (size_t)sy * (size_t)height + (size_t)suv * (size_t)(height / 2u);
    size_t total = frame_bytes * (size_t)frames;
    uint8_t *data = (uint8_t *)malloc(total);
    uint32_t f;

    if (data == NULL) {
        CHECK(data != NULL);
        return;
    }
    for (f = 0; f < frames; ++f) {
        test_make_nv12_frame(data + (size_t)f * frame_bytes, width, height, sy, suv, f, arm_bias, 0xEEu, 0xDDu);
    }
    CHECK(test_write_bytes(path, data, total));
    free(data);
}

static void write_ppm_pair_file(const char *path, uint8_t base)
{
    static const char *const HEADER = "P6\n2 2\n255\n";
    uint8_t raster[12];
    uint32_t i;

    for (i = 0; i < sizeof(raster); ++i) {
        raster[i] = (uint8_t)(base + i);
    }
    CHECK(test_write_parts(path, HEADER, strlen(HEADER), raster, sizeof(raster)));
}

static int check_pair_values(const isp_eval_pair_frame *pair, uint32_t expected_index)
{
    uint8_t off_y = (uint8_t)((expected_index * 7u) & 0xFFu);
    uint8_t on_y = (uint8_t)((40u + expected_index * 7u) & 0xFFu);
    uint8_t off_u = (uint8_t)((expected_index * 3u) & 0xFFu);
    uint8_t off_v = (uint8_t)((128u + expected_index * 5u) & 0xFFu);
    uint8_t on_u = (uint8_t)((20u + expected_index * 3u) & 0xFFu);
    uint8_t on_v = (uint8_t)((128u + 10u + expected_index * 5u) & 0xFFu);

    return pair->frame_index == expected_index && pair->is_warmup == (expected_index < 1u) &&
           pair->a.format == ISP_EVAL_PIX_NV12 && pair->b.format == ISP_EVAL_PIX_NV12 &&
           pair->a.width == 4u && pair->a.height == 4u && pair->b.width == 4u && pair->b.height == 4u &&
           pair->a.stride[0] == 8u && pair->a.stride[1] == 6u && pair->b.stride[0] == 8u &&
           pair->b.stride[1] == 6u && pair->a.data[1] == pair->a.data[0] + 32 &&
           pair->b.data[1] == pair->b.data[0] + 32 && pair->a.range == ISP_EVAL_RANGE_LIMITED &&
           pair->b.range == ISP_EVAL_RANGE_LIMITED && pair->a.matrix == ISP_EVAL_MATRIX_BT709 &&
           pair->b.matrix == ISP_EVAL_MATRIX_BT709 && pair->a.data[0][0] == off_y &&
           pair->b.data[0][0] == on_y && pair->a.data[1][0] == off_u && pair->a.data[1][1] == off_v &&
           pair->b.data[1][0] == on_u && pair->b.data[1][1] == on_v;
}

static void test_nv12_pair_flow(void)
{
    char manifest_path[1024];
    char off_path[1024];
    char on_path[1024];
    isp_eval_manifest m;
    isp_eval_source *a = NULL;
    isp_eval_source *b = NULL;
    isp_eval_source *sources[2];
    isp_eval_pair_reader reader;
    isp_eval_pair_frame pair;
    isp_eval_error err;
    isp_eval_eval_input input;
    uint32_t expected;
    int i;

    tmp_file(manifest_path, sizeof(manifest_path), "manifest.ini");
    tmp_file(off_path, sizeof(off_path), "media/off.nv12");
    tmp_file(on_path, sizeof(on_path), "media/on.nv12");
    write_nv12_frames(off_path, 4u, 4u, 6u, 8u, 6u, 0);
    write_nv12_frames(on_path, 4u, 4u, 6u, 8u, 6u, 40);
    CHECK(test_write_text(manifest_path, NV12_MANIFEST));

    isp_eval_error_clear(&err);
    memset(&m, 0, sizeof(m));
    CHECK(isp_eval_manifest_load_file(manifest_path, &m, &err) == ISP_EVAL_OK);
    CHECK_CONTAINS(m.arm_a.path, "/media/off.nv12");
    CHECK_CONTAINS(m.arm_b.path, "/media/on.nv12");
    CHECK(m.roi_count == 2u);

    CHECK(isp_eval_file_source_open(&m.arm_a, &a, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_file_source_open(&m.arm_b, &b, &err) == ISP_EVAL_OK);
    memset(&input, 0, sizeof(input));
    input.manifest = &m;
    input.arm_a = a;
    input.arm_b = b;
    CHECK(isp_eval_pair_reader_open(&input, &reader, &err) == ISP_EVAL_OK);
    expected = 0u;
    for (;;) {
        isp_eval_status st = isp_eval_pair_reader_next(&reader, &pair, &err);

        if (st == ISP_EVAL_EOF) {
            break;
        }
        CHECK(st == ISP_EVAL_OK);
        if (st != ISP_EVAL_OK) {
            break;
        }
        CHECK(check_pair_values(&pair, expected));
        ++expected;
    }
    CHECK(expected == 5u);
    CHECK(isp_eval_pair_reader_next(&reader, &pair, &err) == ISP_EVAL_EOF);

    /* Reopening the pair reader resets and streams the same sources again. */
    CHECK(isp_eval_pair_reader_open(&input, &reader, &err) == ISP_EVAL_OK);
    expected = 0u;
    for (;;) {
        isp_eval_status st = isp_eval_pair_reader_next(&reader, &pair, &err);

        if (st == ISP_EVAL_EOF) {
            break;
        }
        CHECK(st == ISP_EVAL_OK);
        if (st != ISP_EVAL_OK) {
            break;
        }
        CHECK(check_pair_values(&pair, expected));
        ++expected;
    }
    CHECK(expected == 5u);
    isp_eval_source_close(a);
    isp_eval_source_close(b);

    /* Repeated open/close and paired streaming cycles. */
    sources[0] = NULL;
    sources[1] = NULL;
    for (i = 0; i < 5; ++i) {
        uint32_t count = 0u;

        isp_eval_error_clear(&err);
        CHECK(isp_eval_file_source_open(&m.arm_a, &sources[0], &err) == ISP_EVAL_OK);
        CHECK(isp_eval_file_source_open(&m.arm_b, &sources[1], &err) == ISP_EVAL_OK);
        if (sources[0] != NULL && sources[1] != NULL) {
            input.arm_a = sources[0];
            input.arm_b = sources[1];
            CHECK(isp_eval_pair_reader_open(&input, &reader, &err) == ISP_EVAL_OK);
            while (isp_eval_pair_reader_next(&reader, &pair, &err) == ISP_EVAL_OK) {
                ++count;
            }
            CHECK(count == 5u);
        }
        isp_eval_source_close(sources[0]);
        isp_eval_source_close(sources[1]);
        sources[0] = NULL;
        sources[1] = NULL;
    }
}

static void test_ppm_pair_flow(void)
{
    char manifest_path[1024];
    char off_path[1024];
    char on_path[1024];
    isp_eval_manifest m;
    isp_eval_source *a = NULL;
    isp_eval_source *b = NULL;
    isp_eval_pair_reader reader;
    isp_eval_pair_frame pair;
    isp_eval_error err;
    isp_eval_eval_input input;
    uint32_t i;

    tmp_file(manifest_path, sizeof(manifest_path), "manifest_ppm.ini");
    tmp_file(off_path, sizeof(off_path), "media/off.ppm");
    tmp_file(on_path, sizeof(on_path), "media/on.ppm");
    write_ppm_pair_file(off_path, 0x10u);
    write_ppm_pair_file(on_path, 0x80u);
    CHECK(test_write_text(manifest_path, PPM_MANIFEST));

    isp_eval_error_clear(&err);
    memset(&m, 0, sizeof(m));
    CHECK(isp_eval_manifest_load_file(manifest_path, &m, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_file_source_open(&m.arm_a, &a, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_file_source_open(&m.arm_b, &b, &err) == ISP_EVAL_OK);
    memset(&input, 0, sizeof(input));
    input.manifest = &m;
    input.arm_a = a;
    input.arm_b = b;
    CHECK(isp_eval_pair_reader_open(&input, &reader, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_pair_reader_next(&reader, &pair, &err) == ISP_EVAL_OK);
    CHECK(pair.frame_index == 0u && !pair.is_warmup);
    CHECK(pair.a.format == ISP_EVAL_PIX_RGB24 && pair.b.format == ISP_EVAL_PIX_RGB24);
    CHECK(pair.a.width == 2u && pair.a.height == 2u);
    CHECK(pair.a.data[1] == NULL && pair.b.data[1] == NULL);
    CHECK(pair.a.stride[0] == 6u && pair.a.stride[1] == 0u);
    CHECK(pair.b.stride[0] == 6u && pair.b.stride[1] == 0u);
    CHECK(pair.a.range == ISP_EVAL_RANGE_FULL && pair.a.matrix == ISP_EVAL_MATRIX_RGB);
    for (i = 0; i < 12u; ++i) {
        CHECK(pair.a.data[0][i] == (uint8_t)(0x10u + i));
        CHECK(pair.b.data[0][i] == (uint8_t)(0x80u + i));
    }
    CHECK(isp_eval_pair_reader_next(&reader, &pair, &err) == ISP_EVAL_EOF);
    isp_eval_source_close(a);
    isp_eval_source_close(b);
}

static void test_pair_failures(void)
{
    char manifest_path[1024];
    char buf[8192];
    isp_eval_manifest m;
    isp_eval_source *a = NULL;
    isp_eval_source *b = NULL;
    isp_eval_pair_reader reader;
    isp_eval_error err;
    isp_eval_eval_input input;
    isp_eval_status st;

    tmp_file(manifest_path, sizeof(manifest_path), "manifest_bad.ini");

    /* Out-of-bounds ROI: manifest loads, pair reader rejects with MISMATCH. */
    (void)snprintf(buf, sizeof(buf), "%s", NV12_MANIFEST);
    CHECK(replace_inplace(buf, sizeof(buf), "x = 0\ny = 0\nwidth = 2\nheight = 2\nrole = primary",
                          "x = 3\ny = 0\nwidth = 2\nheight = 2\nrole = primary"));
    CHECK(test_write_text(manifest_path, buf));
    memset(&m, 0, sizeof(m));
    CHECK(isp_eval_manifest_load_file(manifest_path, &m, &err) == ISP_EVAL_OK);
    CHECK(m.roi_count == 2u);
    CHECK(isp_eval_file_source_open(&m.arm_a, &a, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_file_source_open(&m.arm_b, &b, &err) == ISP_EVAL_OK);
    memset(&input, 0, sizeof(input));
    input.manifest = &m;
    input.arm_a = a;
    input.arm_b = b;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_pair_reader_open(&input, &reader, &err) == ISP_EVAL_ERR_MISMATCH);
    CHECK_CONTAINS(err.message, "invalid_roi");
    isp_eval_source_close(a);
    isp_eval_source_close(b);
    a = NULL;
    b = NULL;

    /* No primary ROI. */
    (void)snprintf(buf, sizeof(buf), "%s", NV12_MANIFEST);
    CHECK(replace_inplace(buf, sizeof(buf), "role = primary", "role = guard"));
    CHECK(test_write_text(manifest_path, buf));
    memset(&m, 0, sizeof(m));
    CHECK(isp_eval_manifest_load_file(manifest_path, &m, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_file_source_open(&m.arm_a, &a, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_file_source_open(&m.arm_b, &b, &err) == ISP_EVAL_OK);
    input.manifest = &m;
    input.arm_a = a;
    input.arm_b = b;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_pair_reader_open(&input, &reader, &err) == ISP_EVAL_ERR_MISMATCH);
    CHECK_CONTAINS(err.message, "missing_primary_roi");
    isp_eval_source_close(a);
    isp_eval_source_close(b);
    a = NULL;
    b = NULL;

    /* Sequence out of range. */
    (void)snprintf(buf, sizeof(buf), "%s", NV12_MANIFEST);
    CHECK(replace_inplace(buf, sizeof(buf), "start_frame = 1", "start_frame = 5"));
    CHECK(replace_inplace(buf, sizeof(buf), "frame_count = 4", "frame_count = 2"));
    CHECK(test_write_text(manifest_path, buf));
    memset(&m, 0, sizeof(m));
    CHECK(isp_eval_manifest_load_file(manifest_path, &m, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_file_source_open(&m.arm_a, &a, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_file_source_open(&m.arm_b, &b, &err) == ISP_EVAL_OK);
    input.manifest = &m;
    input.arm_a = a;
    input.arm_b = b;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_pair_reader_open(&input, &reader, &err) == ISP_EVAL_ERR_MISMATCH);
    CHECK_CONTAINS(err.message, "sequence_out_of_range");
    isp_eval_source_close(a);
    isp_eval_source_close(b);
    a = NULL;
    b = NULL;

    /* A/B range mismatch. */
    (void)snprintf(buf, sizeof(buf), "%s", NV12_MANIFEST);
    CHECK(replace_inplace(buf, sizeof(buf),
                          "path = media/on.nv12\n"
                          "format = nv12\n"
                          "width = 4\n"
                          "height = 4\n"
                          "frames = 6\n"
                          "stride_y = 8\n"
                          "stride_uv = 6\n"
                          "range = limited\n",
                          "path = media/on.nv12\n"
                          "format = nv12\n"
                          "width = 4\n"
                          "height = 4\n"
                          "frames = 6\n"
                          "stride_y = 8\n"
                          "stride_uv = 6\n"
                          "range = full\n"));
    CHECK(test_write_text(manifest_path, buf));
    memset(&m, 0, sizeof(m));
    CHECK(isp_eval_manifest_load_file(manifest_path, &m, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_file_source_open(&m.arm_a, &a, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_file_source_open(&m.arm_b, &b, &err) == ISP_EVAL_OK);
    input.manifest = &m;
    input.arm_a = a;
    input.arm_b = b;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_pair_reader_open(&input, &reader, &err) == ISP_EVAL_ERR_MISMATCH);
    CHECK_CONTAINS(err.message, "ab_mismatch: range");
    isp_eval_source_close(a);
    isp_eval_source_close(b);
    a = NULL;
    b = NULL;

    /* switch_confirmed = no. */
    (void)snprintf(buf, sizeof(buf), "%s", NV12_MANIFEST);
    CHECK(replace_inplace(buf, sizeof(buf), "switch_confirmed = yes", "switch_confirmed = no"));
    CHECK(test_write_text(manifest_path, buf));
    memset(&m, 0, sizeof(m));
    CHECK(isp_eval_manifest_load_file(manifest_path, &m, &err) == ISP_EVAL_OK);
    CHECK(!m.switch_confirmed);
    CHECK(isp_eval_file_source_open(&m.arm_a, &a, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_file_source_open(&m.arm_b, &b, &err) == ISP_EVAL_OK);
    input.manifest = &m;
    input.arm_a = a;
    input.arm_b = b;
    isp_eval_error_clear(&err);
    st = isp_eval_pair_reader_open(&input, &reader, &err);
    CHECK(st == ISP_EVAL_ERR_MISSING_INPUT);
    CHECK_STR_EQ(err.message, "switch_not_confirmed");
    isp_eval_source_close(a);
    isp_eval_source_close(b);
    a = NULL;
    b = NULL;

    /* Missing arm file: manifest loads, opening the source fails with IO. */
    (void)snprintf(buf, sizeof(buf), "%s", NV12_MANIFEST);
    CHECK(replace_inplace(buf, sizeof(buf), "media/off.nv12", "media/does_not_exist.nv12"));
    CHECK(test_write_text(manifest_path, buf));
    memset(&m, 0, sizeof(m));
    CHECK(isp_eval_manifest_load_file(manifest_path, &m, &err) == ISP_EVAL_OK);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_file_source_open(&m.arm_a, &a, &err) == ISP_EVAL_ERR_IO);
    CHECK(a == NULL);
    CHECK_CONTAINS(err.message, "cannot open");
}

static void test_from_other_cwd(void)
{
    char manifest_path[1024];
    char off_path[1024];
    char on_path[1024];
    char buf[8192];
    isp_eval_manifest m;
    isp_eval_source *a = NULL;
    isp_eval_frame_view frame;
    isp_eval_error err;

    tmp_file(manifest_path, sizeof(manifest_path), "cwd_manifest.ini");
    tmp_file(off_path, sizeof(off_path), "media/cwd_off.nv12");
    tmp_file(on_path, sizeof(on_path), "media/cwd_on.nv12");
    write_nv12_frames(off_path, 4u, 4u, 6u, 8u, 6u, 0);
    write_nv12_frames(on_path, 4u, 4u, 6u, 8u, 6u, 40);
    (void)snprintf(buf, sizeof(buf), "%s", NV12_MANIFEST);
    CHECK(replace_inplace(buf, sizeof(buf), "media/off.nv12", "media/cwd_off.nv12"));
    CHECK(replace_inplace(buf, sizeof(buf), "media/on.nv12", "media/cwd_on.nv12"));
    CHECK(replace_inplace(buf, sizeof(buf), "start_frame = 1", "start_frame = 0"));
    CHECK(replace_inplace(buf, sizeof(buf), "frame_count = 4", "frame_count = 2"));
    CHECK(replace_inplace(buf, sizeof(buf), "warmup_frames = 1", "warmup_frames = 0"));
    CHECK(test_write_text(manifest_path, buf));

    memset(&m, 0, sizeof(m));
    isp_eval_error_clear(&err);
    if (isp_eval_manifest_load_file("../cwd_manifest.ini", &m, &err) != ISP_EVAL_OK) {
        ++g_checks;
        ++g_failures;
        fprintf(stderr, "FAIL [cwd manifest load]: %s\n", err.message);
        return;
    }
    CHECK(m.schema_version == 1u);
    CHECK_STR_EQ(m.arm_a.path, off_path);
    CHECK_STR_EQ(m.arm_b.path, on_path);
    /* Read from the loaded spec after moving away from its original anchor. */
    CHECK(test_change_dir("..") == 0);
    CHECK(isp_eval_file_source_open(&m.arm_a, &a, &err) == ISP_EVAL_OK);
    if (a != NULL) {
        CHECK(isp_eval_source_next(a, &frame, &err) == ISP_EVAL_OK);
        CHECK(frame.data[0][0] == 0u);
        isp_eval_source_close(a);
    }
}

int main(int argc, char **argv)
{
    if (argc > 1 && strcmp(argv[1], "--from-other-cwd") == 0) {
        test_from_other_cwd();
    } else {
        test_nv12_pair_flow();
        test_ppm_pair_flow();
        test_pair_failures();
    }

    if (g_failures != 0) {
        fprintf(stderr, "io pair test: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    printf("io pair test: %d checks passed\n", g_checks);
    return 0;
}
