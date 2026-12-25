#ifndef ISP_EVAL_TESTS_IO_UTIL_H
#define ISP_EVAL_TESTS_IO_UTIL_H

#include "isp_eval/isp_eval.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                                                  \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (!(cond)) {                                                                               \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                          \
        }                                                                                            \
    } while (0)

#define CHECK_STR_EQ(actual, expected)                                                               \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (strcmp((actual), (expected)) != 0) {                                                     \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: \"%s\" != \"%s\"\n", __FILE__, __LINE__, (actual),           \
                    (expected));                                                                     \
        }                                                                                            \
    } while (0)

#define CHECK_CONTAINS(haystack, needle)                                                             \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (strstr((haystack), (needle)) == NULL) {                                                  \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: \"%s\" does not contain \"%s\"\n", __FILE__, __LINE__,       \
                    (haystack), (needle));                                                           \
        }                                                                                            \
    } while (0)

static inline void test_join_path(char *dst, size_t cap, const char *root, const char *rel)
{
    (void)snprintf(dst, cap, "%s/%s", root, rel);
}

static inline int test_write_bytes(const char *path, const void *data, size_t len)
{
    FILE *fp = fopen(path, "wb");

    if (fp == NULL) {
        return 0;
    }
    if (len > 0u && fwrite(data, 1u, len, fp) != len) {
        (void)fclose(fp);
        return 0;
    }
    return fclose(fp) == 0;
}

static inline int test_write_parts(const char *path, const void *a, size_t alen, const void *b, size_t blen)
{
    FILE *fp = fopen(path, "wb");

    if (fp == NULL) {
        return 0;
    }
    if (alen > 0u && fwrite(a, 1u, alen, fp) != alen) {
        (void)fclose(fp);
        return 0;
    }
    if (blen > 0u && fwrite(b, 1u, blen, fp) != blen) {
        (void)fclose(fp);
        return 0;
    }
    return fclose(fp) == 0;
}

static inline int test_write_text(const char *path, const char *text)
{
    return test_write_bytes(path, text, strlen(text));
}

static inline void test_fill_repeat(char *dst, size_t count, char ch)
{
    size_t i;

    for (i = 0; i < count; ++i) {
        dst[i] = ch;
    }
    dst[count] = '\0';
}

static inline size_t test_file_size(const char *path)
{
    FILE *fp = fopen(path, "rb");
    long size;

    if (fp == NULL) {
        return 0u;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        (void)fclose(fp);
        return 0u;
    }
    size = ftell(fp);
    (void)fclose(fp);
    return size > 0 ? (size_t)size : 0u;
}

static inline void test_make_nv12_frame(uint8_t *frame, uint32_t width, uint32_t height, uint32_t stride_y,
                                        uint32_t stride_uv, uint32_t frame_index, int arm_bias, uint8_t y_pad,
                                        uint8_t uv_pad)
{
    uint32_t x;
    uint32_t y;
    uint8_t *y_plane = frame;
    uint8_t *uv_plane = frame + (size_t)stride_y * (size_t)height;

    memset(frame, y_pad, (size_t)stride_y * (size_t)height);
    memset(uv_plane, uv_pad, (size_t)stride_uv * (size_t)(height / 2u));
    for (y = 0; y < height; ++y) {
        for (x = 0; x < width; ++x) {
            y_plane[(size_t)y * stride_y + x] =
                (uint8_t)((arm_bias + (int)frame_index * 7 + (int)(y * width + x)) & 0xFF);
        }
    }
    for (y = 0; y < height / 2u; ++y) {
        uint32_t c;

        for (c = 0; c < width / 2u; ++c) {
            uint8_t *uv = uv_plane + (size_t)y * stride_uv + (size_t)c * 2u;

            uv[0] = (uint8_t)((arm_bias / 2 + (int)frame_index * 3 + (int)(y * 2u + c)) & 0xFF);
            uv[1] = (uint8_t)((128 + arm_bias / 4 + (int)frame_index * 5 - (int)(y + c)) & 0xFF);
        }
    }
}

#endif /* ISP_EVAL_TESTS_IO_UTIL_H */
