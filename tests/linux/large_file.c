/* Test-only: exercise Release libisp_eval_io without allocating huge media. */
#define _POSIX_C_SOURCE 200809L
#include "isp_eval/source.h"

#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

_Static_assert(sizeof(off_t) >= 8, "the sparse fixture needs a 64-bit off_t");

static void need(int condition, const char *message)
{
    if (!condition) {
        (void)fprintf(stderr, "linux large-file test: %s\n", message);
        exit(EXIT_FAILURE);
    }
}

static void sparse(int fd, uint64_t length)
{
    if (ftruncate(fd, (off_t)length) != 0) {
        perror("ftruncate test fixture");
        exit(EXIT_FAILURE);
    }
}

static void expect(isp_eval_source_spec *spec, isp_eval_status expected, const char *why)
{
    isp_eval_error err = {0};
    isp_eval_source *input = NULL;
    isp_eval_source_info info;
    isp_eval_frame_view view;
    isp_eval_status status = isp_eval_file_source_open(spec, &input, &err);

    if (status != expected ||
        (why != NULL && strstr(err.message, why) == NULL)) {
        (void)fprintf(stderr, "expected status %d (%s), got %d (%s)\n", (int)expected,
                      why != NULL ? why : "success", (int)status, err.message);
        isp_eval_source_close(input);
        exit(EXIT_FAILURE);
    }
    if (expected == ISP_EVAL_OK) {
        need(isp_eval_source_get_info(input, &info, &err) == ISP_EVAL_OK &&
                 info.frame_count == spec->frames, "frame count mismatch");
        need(isp_eval_source_next(input, &view, &err) == ISP_EVAL_OK &&
                 view.data[0][0] == 0x42 && view.data[1][0] == 0x63,
             "offset 0 did not give the expected Y/UV bytes");
        need(isp_eval_source_reset(input, &err) == ISP_EVAL_OK &&
                 isp_eval_source_next(input, &view, &err) == ISP_EVAL_OK &&
                 view.data[0][0] == 0x42, "reset/seek did not return to the first frame");
        isp_eval_source_close(input);
    } else {
        need(input == NULL, "failure returned a source");
    }
}

int main(int argc, char **argv)
{
    const uint8_t first[6] = {0x42, 1, 2, 3, 0x63, 4};
    const uint64_t lengths[] = {UINT64_C(2147483646), UINT64_C(2147483652), UINT64_C(4294967298)};
    static const char *mismatch[] = {"got 2147483646 bytes", "got 2147483652 bytes", "got 4294967298 bytes"};
    isp_eval_source_spec spec = {0};
    int fd;
    int is32;
    size_t i;

    need(argc == 2 && (strcmp(argv[1], "i686") == 0 || strcmp(argv[1], "x86_64") == 0), "expected target");
    is32 = strcmp(argv[1], "i686") == 0;
    need(sizeof(void *) == (is32 ? 4u : 8u) && sizeof(size_t) == sizeof(void *) &&
             sizeof(long) == sizeof(void *) && (LONG_MAX == INT32_MAX) == is32, "wrong data model");
    (void)strcpy(spec.path, "sparse.nv12");
    spec.format = ISP_EVAL_PIX_NV12;
    spec.width = spec.height = spec.stride_y = spec.stride_uv = 2;
    spec.range = ISP_EVAL_RANGE_LIMITED;
    spec.matrix = ISP_EVAL_MATRIX_BT709;
    fd = open(spec.path, O_WRONLY | O_CREAT | O_EXCL, 0600);
    need(fd >= 0, "cannot create fresh fixture");
    need(write(fd, first, sizeof(first)) == (ssize_t)sizeof(first), "cannot write the first frame");

    for (i = 0; i < sizeof(lengths) / sizeof(lengths[0]); ++i) {
        sparse(fd, lengths[i]);
        spec.frames = (uint32_t)(lengths[i] / sizeof(first));
        if (is32 && i != 0u) {
            /* fopen64 can open it, but fseek/ftell still expose signed long. */
            expect(&spec, ISP_EVAL_ERR_IO, "source file");
        } else {
            expect(&spec, ISP_EVAL_OK, NULL);
            --spec.frames;
            expect(&spec, ISP_EVAL_ERR_FORMAT, mismatch[i]);
        }
    }

    sparse(fd, sizeof(first));
    spec.frames = 1;
    spec.stride_y = spec.stride_uv = UINT32_MAX - 1u;
    expect(&spec, ISP_EVAL_ERR_FORMAT, is32 ? "frame size is too large" : "got 6 bytes");
    spec.frames = UINT32_MAX;
    expect(&spec, ISP_EVAL_ERR_FORMAT, "total size overflow");
    need(close(fd) == 0 && unlink(spec.path) == 0, "cannot remove sparse fixture");
    (void)printf("%s: sparse 2/4 GiB boundaries, first-frame/reset, declared-size overflow checked\n", argv[1]);
    return EXIT_SUCCESS;
}
