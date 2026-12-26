/*
 * W1 public-core unit regression for the shared v0.4 target-reference
 * identity check.
 *
 * Covers exact full-frame reuse, highly similar but distinct references,
 * local-only pixel equality, declared range/matrix + padded strides,
 * contract grid-cell identity (including legal independent reference
 * dimensions and local cell equality), old-module no-op behavior, and
 * frame-index reason reporting. No module evaluator or QA code is modified
 * or needed.
 */
#include "isp_eval/analysis.h"
#include "isp_eval/frame.h"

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

#define CHECK_REASON(actual, needle)                                                                 \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (strstr((actual), (needle)) == NULL) {                                                    \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: reason '%s' lacks '%s'\n", __FILE__, __LINE__, (actual),    \
                    (needle));                                                                       \
        }                                                                                            \
    } while (0)

#define TEST_W 24u
#define TEST_H 12u
#define TEST_SY 32u
#define TEST_SUV 30u
#define TEST_RGB_STRIDE 77u
#define TEST_RGB_BYTES (TEST_W * TEST_H * 3u)
#define TEST_NV12_BYTES (TEST_SY * TEST_H + TEST_SUV * (TEST_H / 2u))
#define TEST_RGB_PAD_BYTES (TEST_RGB_STRIDE * TEST_H)

static void fill_arm_nv12(uint8_t *buf, uint32_t w, uint32_t h, uint32_t sy, uint32_t suv)
{
    uint32_t x;
    uint32_t y;

    memset(buf, 0xCD, (size_t)sy * h + (size_t)suv * (h / 2u));
    for (y = 0u; y < h; ++y) {
        for (x = 0u; x < w; ++x) {
            buf[(size_t)y * sy + x] = (uint8_t)(40u + ((x * 7u + y * 5u) % 160u));
        }
    }
    for (y = 0u; y < h / 2u; ++y) {
        for (x = 0u; x < w / 2u; ++x) {
            size_t off = (size_t)sy * h + (size_t)y * suv + (size_t)x * 2u;
            buf[off] = (uint8_t)(52u + ((x * 11u + y * 7u) % 150u));
            buf[off + 1u] = (uint8_t)(66u + ((x * 13u + y * 5u) % 140u));
        }
    }
}

static void make_nv12_view(isp_eval_frame_view *view, uint8_t *buf, uint32_t w, uint32_t h, uint32_t sy,
                           uint32_t suv, isp_eval_yuv_range range, isp_eval_yuv_matrix matrix)
{
    memset(view, 0, sizeof(*view));
    view->format = ISP_EVAL_PIX_NV12;
    view->width = w;
    view->height = h;
    view->data[0] = buf;
    view->data[1] = buf + (size_t)sy * h;
    view->stride[0] = sy;
    view->stride[1] = suv;
    view->range = range;
    view->matrix = matrix;
}

static void make_rgb_view(isp_eval_frame_view *view, uint8_t *buf, uint32_t w, uint32_t h, uint32_t stride)
{
    memset(view, 0, sizeof(*view));
    view->format = ISP_EVAL_PIX_RGB24;
    view->width = w;
    view->height = h;
    view->data[0] = buf;
    view->data[1] = NULL;
    view->stride[0] = stride;
    view->stride[1] = 0u;
    view->range = ISP_EVAL_RANGE_FULL;
    view->matrix = ISP_EVAL_MATRIX_RGB;
}

/* Decode arm NV12 into a packed RGB buffer (target rows padded separately). */
static bool decode_arm_to_rgb(const isp_eval_frame_view *arm, uint8_t *rgb, uint32_t rgb_stride)
{
    isp_eval_error err;
    isp_eval_status status;

    isp_eval_error_clear(&err);
    status = isp_eval_frame_to_rgb8(arm, 0u, 0u, arm->width, arm->height, rgb, rgb_stride, &err);
    return status == ISP_EVAL_OK;
}

static void set_ref_rgb_from_arm(uint8_t *ref_buf, uint32_t stride, const uint8_t *packed)
{
    uint32_t y;

    memset(ref_buf, 0xEE, (size_t)stride * TEST_H);
    for (y = 0u; y < TEST_H; ++y) {
        memcpy(ref_buf + (size_t)y * stride, packed + (size_t)y * TEST_W * 3u, TEST_W * 3u);
    }
}

static void test_full_frame_frame_identity(void)
{
    uint8_t arm_buf[TEST_NV12_BYTES];
    uint8_t packed[TEST_RGB_BYTES];
    uint8_t ref_buf[TEST_RGB_PAD_BYTES];
    isp_eval_frame_view arm;
    isp_eval_frame_view ref;
    char reason[ISP_EVAL_REASON_MAX];
    isp_eval_target_ref_check_result r;

    fill_arm_nv12(arm_buf, TEST_W, TEST_H, TEST_SY, TEST_SUV);
    make_nv12_view(&arm, arm_buf, TEST_W, TEST_H, TEST_SY, TEST_SUV, ISP_EVAL_RANGE_LIMITED,
                   ISP_EVAL_MATRIX_BT709);
    CHECK(decode_arm_to_rgb(&arm, packed, TEST_W * 3u));

    /* Exact decoded arm pixels as target -> self-referential with frame index. */
    set_ref_rgb_from_arm(ref_buf, TEST_RGB_STRIDE, packed);
    make_rgb_view(&ref, ref_buf, TEST_W, TEST_H, TEST_RGB_STRIDE);
    r = isp_eval_target_ref_check_frames(ISP_EVAL_MODULE_COLOR_TRANSFORM, ISP_EVAL_REF_FULL_COLOR, &ref, &arm, NULL,
                                         NULL, 7u, reason, sizeof(reason));
    CHECK(r == ISP_EVAL_TARGET_REF_SELF_REFERENTIAL);
    CHECK_REASON(reason, "reference_equals_input:full_color:frame=7");

    /* Same check with NULL reason must not crash and must still detect. */
    r = isp_eval_target_ref_check_frames(ISP_EVAL_MODULE_COLOR_TRANSFORM, ISP_EVAL_REF_FULL_COLOR, &ref, &arm, NULL,
                                         NULL, 0u, NULL, 0u);
    CHECK(r == ISP_EVAL_TARGET_REF_SELF_REFERENTIAL);

    /* Highly similar but different: one channel byte in one pixel differs. */
    ref_buf[5u] = (uint8_t)(ref_buf[5u] == 255u ? 254u : ref_buf[5u] + 1u);
    make_rgb_view(&ref, ref_buf, TEST_W, TEST_H, TEST_RGB_STRIDE);
    r = isp_eval_target_ref_check_frames(ISP_EVAL_MODULE_COLOR_TRANSFORM, ISP_EVAL_REF_FULL_COLOR, &ref, &arm, NULL,
                                         NULL, 0u, reason, sizeof(reason));
    CHECK(r == ISP_EVAL_TARGET_REF_INDEPENDENT);

    /* Local-only pixel equality: only the top-left quadrant matches input. */
    set_ref_rgb_from_arm(ref_buf, TEST_RGB_STRIDE, packed);
    {
        uint32_t y;
        for (y = 0u; y < TEST_H / 2u; ++y) {
            uint32_t x;
            for (x = TEST_W / 2u; x < TEST_W; ++x) {
                size_t off = (size_t)y * TEST_RGB_STRIDE + (size_t)x * 3u;
                ref_buf[off] = (uint8_t)(ref_buf[off] ^ 0x55u);
            }
        }
    }
    make_rgb_view(&ref, ref_buf, TEST_W, TEST_H, TEST_RGB_STRIDE);
    r = isp_eval_target_ref_check_frames(ISP_EVAL_MODULE_COLOR_TRANSFORM, ISP_EVAL_REF_FULL_COLOR, &ref, &arm, NULL,
                                         NULL, 0u, reason, sizeof(reason));
    CHECK(r == ISP_EVAL_TARGET_REF_INDEPENDENT);

    /* Declared full-range BT.601 with padded stride: decode with the frame's
     * own declared metadata and still detect exact equality. */
    fill_arm_nv12(arm_buf, TEST_W, TEST_H, TEST_SY, TEST_SUV);
    make_nv12_view(&arm, arm_buf, TEST_W, TEST_H, TEST_SY, TEST_SUV, ISP_EVAL_RANGE_FULL, ISP_EVAL_MATRIX_BT601);
    CHECK(decode_arm_to_rgb(&arm, packed, TEST_W * 3u));
    set_ref_rgb_from_arm(ref_buf, TEST_RGB_STRIDE, packed);
    make_rgb_view(&ref, ref_buf, TEST_W, TEST_H, TEST_RGB_STRIDE);
    r = isp_eval_target_ref_check_frames(ISP_EVAL_MODULE_DEHAZE, ISP_EVAL_REF_FULL_COLOR, &ref, &arm, NULL, NULL,
                                         3u, reason, sizeof(reason));
    CHECK(r == ISP_EVAL_TARGET_REF_SELF_REFERENTIAL);
    CHECK_REASON(reason, "reference_equals_input:full_color:frame=3");

    /* Compact stride arm with same pixels also detects exact equality. */
    {
        uint8_t compact[TEST_W * TEST_H + TEST_W * (TEST_H / 2u)];
        uint32_t y;
        uint32_t x;
        isp_eval_frame_view arm_compact;

        memset(compact, 0x11, sizeof(compact));
        for (y = 0u; y < TEST_H; ++y) {
            for (x = 0u; x < TEST_W; ++x) {
                compact[(size_t)y * TEST_W + x] = arm_buf[(size_t)y * TEST_SY + x];
            }
        }
        for (y = 0u; y < TEST_H / 2u; ++y) {
            for (x = 0u; x < TEST_W; ++x) {
                compact[(size_t)TEST_W * TEST_H + (size_t)y * TEST_W + x] =
                    arm_buf[(size_t)TEST_SY * TEST_H + (size_t)y * TEST_SUV + x];
            }
        }
        make_nv12_view(&arm_compact, compact, TEST_W, TEST_H, TEST_W, TEST_W, ISP_EVAL_RANGE_FULL,
                       ISP_EVAL_MATRIX_BT601);
        r = isp_eval_target_ref_check_frames(ISP_EVAL_MODULE_DEHAZE, ISP_EVAL_REF_FULL_COLOR, &ref, &arm_compact,
                                             NULL, NULL, 0u, reason, sizeof(reason));
        CHECK(r == ISP_EVAL_TARGET_REF_SELF_REFERENTIAL);
    }

    /* Old modules are explicitly not applicable and unaffected. */
    r = isp_eval_target_ref_check_frames(ISP_EVAL_MODULE_CCM, ISP_EVAL_REF_FULL_COLOR, &ref, &arm, NULL, NULL, 0u,
                                         reason, sizeof(reason));
    CHECK(r == ISP_EVAL_TARGET_REF_NOT_APPLICABLE);
    r = isp_eval_target_ref_check_frames(ISP_EVAL_MODULE_DEMOSAIC, ISP_EVAL_REF_FULL_COLOR, &ref, &arm, NULL, NULL,
                                         0u, reason, sizeof(reason));
    CHECK(r == ISP_EVAL_TARGET_REF_NOT_APPLICABLE);
    r = isp_eval_target_ref_check_frames(ISP_EVAL_MODULE_3DNR, ISP_EVAL_REF_FULL_COLOR, &ref, &arm, NULL, NULL, 0u,
                                         reason, sizeof(reason));
    CHECK(r == ISP_EVAL_TARGET_REF_NOT_APPLICABLE);
}

static void fill_chart_arm(uint8_t *arm_buf, uint8_t *packed, uint8_t *ref_buf)
{
    /* 2x2 uniform 4:2:0 blocks: block (0,0) red, (1,0) green, (0,1) blue,
     * (1,1) yellow, plus a neutral guard outside primary. Width/height even. */
    static const uint8_t block_yuv[2][2][3] = {
        {{80u, 90u, 200u}, {140u, 90u, 100u}},
        {{90u, 200u, 100u}, {170u, 100u, 190u}},
    };
    uint32_t x;
    uint32_t y;

    memset(arm_buf, 0x22, TEST_SY * TEST_H + TEST_SUV * (TEST_H / 2u));
    for (y = 0u; y < TEST_H; ++y) {
        for (x = 0u; x < TEST_W; ++x) {
            uint32_t bx = x < TEST_W / 2u ? 0u : 1u;
            uint32_t by = y < TEST_H / 2u ? 0u : 1u;
            arm_buf[(size_t)y * TEST_SY + x] = block_yuv[by][bx][0];
        }
    }
    for (y = 0u; y < TEST_H / 2u; ++y) {
        for (x = 0u; x < TEST_W / 2u; ++x) {
            uint32_t bx = x < TEST_W / 4u ? 0u : 1u;
            uint32_t by = y < TEST_H / 4u ? 0u : 1u;
            size_t off = (size_t)TEST_SY * TEST_H + (size_t)y * TEST_SUV + (size_t)x * 2u;
            arm_buf[off] = block_yuv[by][bx][1];
            arm_buf[off + 1u] = block_yuv[by][bx][2];
        }
    }
    memset(packed, 0, TEST_RGB_BYTES);
    memset(ref_buf, 0xDC, TEST_RGB_PAD_BYTES);
}

static void test_chart_identity(void)
{
    uint8_t arm_buf[TEST_NV12_BYTES];
    uint8_t packed[TEST_RGB_BYTES];
    uint8_t ref_buf[TEST_RGB_PAD_BYTES];
    uint8_t small_ref[8u * 4u * 3u];
    isp_eval_frame_view arm;
    isp_eval_frame_view ref;
    isp_eval_roi primary;
    isp_eval_ref_spec spec;
    char reason[ISP_EVAL_REASON_MAX];
    isp_eval_target_ref_check_result r;
    uint8_t cell[2][2][3];
    uint32_t row;
    uint32_t col;

    fill_chart_arm(arm_buf, packed, ref_buf);
    make_nv12_view(&arm, arm_buf, TEST_W, TEST_H, TEST_SY, TEST_SUV, ISP_EVAL_RANGE_LIMITED,
                   ISP_EVAL_MATRIX_BT709);
    CHECK(decode_arm_to_rgb(&arm, packed, TEST_W * 3u));

    memset(&primary, 0, sizeof(primary));
    (void)snprintf(primary.name, sizeof(primary.name), "color_chart");
    primary.width = TEST_W;
    primary.height = TEST_H;
    primary.role = ISP_EVAL_ROI_PRIMARY;
    memset(&spec, 0, sizeof(spec));
    spec.chart_cols = 2u;
    spec.chart_rows = 2u;
    spec.chart_inset = 1u;

    /* Whole-frame equality when dimensions match -> self-referential. */
    set_ref_rgb_from_arm(ref_buf, TEST_RGB_STRIDE, packed);
    make_rgb_view(&ref, ref_buf, TEST_W, TEST_H, TEST_RGB_STRIDE);
    r = isp_eval_target_ref_check_frames(ISP_EVAL_MODULE_HSV, ISP_EVAL_REF_COLOR_CHART, &ref, &arm, &primary, &spec,
                                         0u, reason, sizeof(reason));
    CHECK(r == ISP_EVAL_TARGET_REF_SELF_REFERENTIAL);
    CHECK_REASON(reason, "reference_equals_input:color_chart:full_image:frame=0");

    /* Same-size image differing in one pixel is independent (high similarity),
     * and grid cells also differ. */
    ref_buf[(size_t)2u * TEST_RGB_STRIDE + 2u * 3u] ^= 0x01u;
    make_rgb_view(&ref, ref_buf, TEST_W, TEST_H, TEST_RGB_STRIDE);
    r = isp_eval_target_ref_check_frames(ISP_EVAL_MODULE_HSV, ISP_EVAL_REF_COLOR_CHART, &ref, &arm, &primary, &spec,
                                         0u, reason, sizeof(reason));
    CHECK(r == ISP_EVAL_TARGET_REF_INDEPENDENT);

    /* Independent reference dimensions: 8x4 target with 2x2 grid inset=0.
     * First fill ref cells with arm primary cell colors -> grid self-proof. */
    memset(&spec, 0, sizeof(spec));
    spec.chart_cols = 2u;
    spec.chart_rows = 2u;
    spec.chart_inset = 0u;
    make_rgb_view(&ref, ref_buf, TEST_W, TEST_H, TEST_RGB_STRIDE);
    /* Measure the 2x2 arm ROI cell colors from decoded packed primary. */
    for (row = 0u; row < 2u; ++row) {
        for (col = 0u; col < 2u; ++col) {
            uint32_t x0 = col * (TEST_W / 2u);
            uint32_t y0 = row * (TEST_H / 2u);
            uint32_t x;
            uint32_t y;
            uint64_t sum[3] = {0u, 0u, 0u};
            uint64_t n = 0u;
            for (y = y0; y < y0 + TEST_H / 2u; ++y) {
                for (x = x0; x < x0 + TEST_W / 2u; ++x) {
                    size_t off = (size_t)y * TEST_W * 3u + (size_t)x * 3u;
                    sum[0] += packed[off];
                    sum[1] += packed[off + 1u];
                    sum[2] += packed[off + 2u];
                    ++n;
                }
            }
            /* Cells are uniform after 4:2:0 decode; use exact integer mean. */
            cell[row][col][0] = (uint8_t)(sum[0] / n);
            cell[row][col][1] = (uint8_t)(sum[1] / n);
            cell[row][col][2] = (uint8_t)(sum[2] / n);
        }
    }
    memset(small_ref, 0, sizeof(small_ref));
    for (row = 0u; row < 2u; ++row) {
        for (col = 0u; col < 2u; ++col) {
            uint32_t x;
            uint32_t y;
            for (y = 0u; y < 2u; ++y) {
                for (x = 0u; x < 4u; ++x) {
                    size_t off = (size_t)(row * 2u + y) * 24u + (size_t)(col * 4u + x) * 3u;
                    small_ref[off] = cell[row][col][0];
                    small_ref[off + 1u] = cell[row][col][1];
                    small_ref[off + 2u] = cell[row][col][2];
                }
            }
        }
    }
    make_rgb_view(&ref, small_ref, 8u, 4u, 24u);
    r = isp_eval_target_ref_check_frames(ISP_EVAL_MODULE_SATURATION, ISP_EVAL_REF_COLOR_CHART, &ref, &arm,
                                         &primary, &spec, 4u, reason, sizeof(reason));
    CHECK(r == ISP_EVAL_TARGET_REF_SELF_REFERENTIAL);
    CHECK_REASON(reason, "reference_equals_input:color_chart:grid:frame=4");

    /* Legal independent dimensions with distinct cells are not rejected. */
    {
        static const uint8_t palette[2][2][3] = {
            {{200u, 40u, 40u}, {40u, 180u, 40u}},
            {{40u, 40u, 200u}, {200u, 190u, 40u}},
        };
        uint32_t x;
        uint32_t y;
        for (row = 0u; row < 2u; ++row) {
            for (col = 0u; col < 2u; ++col) {
                for (y = 0u; y < 2u; ++y) {
                    for (x = 0u; x < 4u; ++x) {
                        size_t off = (size_t)(row * 2u + y) * 24u + (size_t)(col * 4u + x) * 3u;
                        small_ref[off] = palette[row][col][0];
                        small_ref[off + 1u] = palette[row][col][1];
                        small_ref[off + 2u] = palette[row][col][2];
                    }
                }
            }
        }
    }
    make_rgb_view(&ref, small_ref, 8u, 4u, 24u);
    r = isp_eval_target_ref_check_frames(ISP_EVAL_MODULE_SATURATION, ISP_EVAL_REF_COLOR_CHART, &ref, &arm,
                                         &primary, &spec, 0u, reason, sizeof(reason));
    CHECK(r == ISP_EVAL_TARGET_REF_INDEPENDENT);

    /* Local cell equality (three cells equal, one changed) is independent. */
    memset(small_ref, 0, sizeof(small_ref));
    for (row = 0u; row < 2u; ++row) {
        for (col = 0u; col < 2u; ++col) {
            uint32_t x;
            uint32_t y;
            for (y = 0u; y < 2u; ++y) {
                for (x = 0u; x < 4u; ++x) {
                    size_t off = (size_t)(row * 2u + y) * 24u + (size_t)(col * 4u + x) * 3u;
                    small_ref[off] = cell[row][col][0];
                    small_ref[off + 1u] = cell[row][col][1];
                    small_ref[off + 2u] = cell[row][col][2];
                }
            }
        }
    }
    small_ref[(size_t)2u * 24u + 5u * 3u] = (uint8_t)(small_ref[(size_t)2u * 24u + 5u * 3u] ^ 0x22u);
    make_rgb_view(&ref, small_ref, 8u, 4u, 24u);
    r = isp_eval_target_ref_check_frames(ISP_EVAL_MODULE_SATURATION, ISP_EVAL_REF_COLOR_CHART, &ref, &arm,
                                         &primary, &spec, 0u, reason, sizeof(reason));
    CHECK(r == ISP_EVAL_TARGET_REF_INDEPENDENT);

    /* Old module with chart kind remains not applicable. */
    r = isp_eval_target_ref_check_frames(ISP_EVAL_MODULE_CCM, ISP_EVAL_REF_COLOR_CHART, &ref, &arm, &primary, &spec,
                                         0u, reason, sizeof(reason));
    CHECK(r == ISP_EVAL_TARGET_REF_NOT_APPLICABLE);
}

int main(void)
{
    test_full_frame_frame_identity();
    test_chart_identity();
    if (g_failures != 0) {
        fprintf(stderr, "v0.4 target-ref identity test: %d checks, %d FAILED\n", g_checks, g_failures);
        return 1;
    }
    printf("v0.4 target-ref identity test: %d checks passed\n", g_checks);
    return 0;
}
