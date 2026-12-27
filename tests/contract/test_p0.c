#include "../io/test_io_util.h"

typedef struct stream_fixture {
    isp_eval_source_info info;
    uint32_t cursor;
    uint32_t stride;
    uint32_t bad_metadata_at;
    uint8_t pixels[24u * 12u];
} stream_fixture;

static isp_eval_status info(const isp_eval_source *source, isp_eval_source_info *out, isp_eval_error *err)
{
    const stream_fixture *stream = source->impl;
    (void)err;
    *out = stream->info;
    return ISP_EVAL_OK;
}

static isp_eval_status reset(isp_eval_source *source, isp_eval_error *err)
{
    stream_fixture *stream = source->impl;
    (void)err;
    stream->cursor = 0;
    return ISP_EVAL_OK;
}

static isp_eval_status next(isp_eval_source *source, isp_eval_frame_view *out, isp_eval_error *err)
{
    stream_fixture *stream = source->impl;
    (void)err;
    if (stream->cursor == stream->info.frame_count) {
        return ISP_EVAL_EOF;
    }
    *out = (isp_eval_frame_view){ISP_EVAL_PIX_NV12, 16, 8, {stream->pixels, stream->pixels + stream->stride * 8u},
                                 {stream->stride, stream->stride}, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709};
    if (stream->cursor == stream->bad_metadata_at) {
        out->matrix = ISP_EVAL_MATRIX_BT601;
    }
    stream->pixels[0] = (uint8_t)stream->cursor;
    ++stream->cursor;
    return ISP_EVAL_OK;
}

static const isp_eval_source_ops ops = {info, reset, next, NULL};

static void roi(isp_eval_manifest *m, size_t i, const char *name, uint32_t x, uint32_t y, isp_eval_roi_role role)
{
    isp_eval_roi *r = &m->rois[i];
    (void)snprintf(r->name, sizeof(r->name), "%s", name);
    r->x = x;
    r->y = y;
    r->width = 4;
    r->height = 4;
    r->role = role;
}

int main(void)
{
    const isp_eval_source_info nv12 = {ISP_EVAL_PIX_NV12, 16, 8, 8, ISP_EVAL_RANGE_LIMITED, ISP_EVAL_MATRIX_BT709};
    stream_fixture a = {nv12, 0, 16, UINT32_MAX, {0}};
    stream_fixture b = {nv12, 0, 24, UINT32_MAX, {0}};
    isp_eval_source arm_a = {&ops, &a};
    isp_eval_source arm_b = {&ops, &b};
    isp_eval_manifest m = {0};
    isp_eval_eval_input input = {&m, &arm_a, &arm_b, {NULL}};
    isp_eval_p0_layout layout;
    isp_eval_p0_reader reader;
    isp_eval_pair_frame frame;
    isp_eval_error err;

    m.module = ISP_EVAL_MODULE_FALSE_COLOR_CHART;
    m.switch_confirmed = true;
    m.start_frame = 2;
    m.warmup_frames = 1;
    m.frame_count = 1;
    m.roi_count = 5;
    roi(&m, 0, "neutral_fine", 0, 0, ISP_EVAL_ROI_PRIMARY);
    roi(&m, 1, "color_fine_2", 4, 0, ISP_EVAL_ROI_GUARD);
    roi(&m, 2, "color_wide_2", 8, 0, ISP_EVAL_ROI_GUARD);
    roi(&m, 3, "neutral_flat", 12, 0, ISP_EVAL_ROI_GUARD);
    roi(&m, 4, "neutral_fine_99", 0, 4, ISP_EVAL_ROI_PRIMARY);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_p0_open(&input, m.module, &layout, &reader, &err) == ISP_EVAL_OK);
    CHECK(layout.count == 5 && layout.regions[4].roi == &m.rois[4] && layout.regions[4].group == 99);
    CHECK(layout.regions[1].kind == ISP_EVAL_P0_ROI_COLOR_FINE && layout.regions[1].group == 2);
    if (isp_eval_p0_next(&reader, &frame, &err) == ISP_EVAL_OK) {
        CHECK(frame.is_warmup && frame.frame_index == 1 && frame.a.data[0][0] == 1 && frame.b.data[0][0] == 1);
        CHECK(frame.a.stride[0] == 16 && frame.b.stride[0] == 24);
    } else {
        CHECK(false);
    }
    CHECK(isp_eval_p0_next(&reader, &frame, &err) == ISP_EVAL_OK && !frame.is_warmup && frame.frame_index == 2);
    CHECK(isp_eval_p0_next(&reader, &frame, &err) == ISP_EVAL_EOF && a.cursor == 3 && b.cursor == 3);
    CHECK(isp_eval_p0_open(&input, ISP_EVAL_MODULE_FALSE_COLOR, &layout, &reader, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(layout.count == 0 && !reader.pair.opened);

    roi(&m, 2, "color_wide_3", 8, 0, ISP_EVAL_ROI_GUARD);
    CHECK(isp_eval_p0_open(&input, m.module, &layout, &reader, &err) == ISP_EVAL_ERR_MISSING_INPUT);
    CHECK_STR_EQ(err.message, "unmatched_chart_color_group:color_fine_2");
    CHECK(layout.count == 0 && !reader.pair.opened);
    roi(&m, 2, "color_wide_02", 8, 0, ISP_EVAL_ROI_GUARD);
    CHECK(isp_eval_p0_open(&input, m.module, &layout, &reader, &err) == ISP_EVAL_ERR_MISMATCH);
    CHECK_CONTAINS(err.message, "unexpected_named_roi");
    roi(&m, 2, "color_wide_2", 6, 0, ISP_EVAL_ROI_GUARD);
    CHECK(isp_eval_p0_open(&input, m.module, &layout, &reader, &err) == ISP_EVAL_ERR_MISMATCH);
    CHECK_CONTAINS(err.message, "overlapping_named_rois");
    roi(&m, 2, "color_wide_2", 9, 0, ISP_EVAL_ROI_GUARD);
    CHECK(isp_eval_p0_open(&input, m.module, &layout, &reader, &err) == ISP_EVAL_ERR_MISMATCH);
    CHECK_CONTAINS(err.message, "requires_even");

    m.module = ISP_EVAL_MODULE_LUMA_NR_MULTIFRAME;
    m.frame_count = 4;
    m.roi_count = 2;
    roi(&m, 0, "y_flat", 0, 0, ISP_EVAL_ROI_PRIMARY);
    roi(&m, 1, "y_weak_texture", 4, 0, ISP_EVAL_ROI_GUARD);
    CHECK(isp_eval_p0_open(&input, m.module, &layout, &reader, &err) == ISP_EVAL_ERR_MISSING_INPUT);
    CHECK_STR_EQ(err.message, "static_scene_not_confirmed");
    m.static_scene_confirmed = true;
    m.frame_count = 3;
    CHECK(isp_eval_p0_open(&input, m.module, &layout, &reader, &err) == ISP_EVAL_ERR_MISMATCH);
    CHECK_CONTAINS(err.message, "unsupported_frame_count:expected_4_to_64");
    m.frame_count = 4;
    b.info.range = ISP_EVAL_RANGE_FULL;
    CHECK(isp_eval_p0_open(&input, m.module, &layout, &reader, &err) == ISP_EVAL_ERR_MISMATCH);
    CHECK_CONTAINS(err.message, "ab_mismatch: range");
    b.info.range = ISP_EVAL_RANGE_LIMITED;
    input.arm_b = &arm_a;
    CHECK(isp_eval_p0_open(&input, m.module, &layout, &reader, &err) == ISP_EVAL_ERR_MISMATCH);
    CHECK_STR_EQ(err.message, "aliased_source_handles");
    input.arm_b = &arm_b;
    b.bad_metadata_at = 3;
    CHECK(isp_eval_p0_open(&input, m.module, &layout, &reader, &err) == ISP_EVAL_OK);
    CHECK(isp_eval_p0_next(&reader, &frame, &err) == ISP_EVAL_OK && frame.is_warmup);
    CHECK(isp_eval_p0_next(&reader, &frame, &err) == ISP_EVAL_OK && frame.frame_index == 2);
    CHECK(isp_eval_p0_next(&reader, &frame, &err) == ISP_EVAL_ERR_MISMATCH);
    CHECK_STR_EQ(err.message, "frame_metadata_mismatch:arm_b:frame=3");
    CHECK(frame.a.data[0] == NULL && !reader.pair.opened);
    b.bad_metadata_at = UINT32_MAX;

    m.module = ISP_EVAL_MODULE_CHROMA_NR_MULTIFRAME;
    m.roi_count = 3;
    roi(&m, 0, "uv_flat", 0, 0, ISP_EVAL_ROI_PRIMARY);
    roi(&m, 1, "uv_stable_color", 4, 0, ISP_EVAL_ROI_GUARD);
    roi(&m, 2, "uv_color_detail", 8, 0, ISP_EVAL_ROI_PRIMARY);
    CHECK(isp_eval_p0_open(&input, m.module, &layout, &reader, &err) == ISP_EVAL_ERR_MISMATCH);
    CHECK_STR_EQ(err.message, "named_roi_wrong_role:uv_color_detail");
    m.rois[2].role = ISP_EVAL_ROI_GUARD;
    CHECK(isp_eval_p0_open(&input, m.module, &layout, &reader, &err) == ISP_EVAL_OK);
    m.start_frame = UINT32_MAX - 1u;
    CHECK(isp_eval_p0_open(&input, m.module, &layout, &reader, &err) == ISP_EVAL_ERR_MISMATCH);
    CHECK_STR_EQ(err.message, "p0_budget:scanned_frames");
    m.start_frame = 2;
    m.arm_b.format = ISP_EVAL_PIX_NV12;
    m.arm_b.width = 16;
    m.arm_b.height = 8;
    m.arm_b.stride_y = UINT32_MAX;
    CHECK(isp_eval_p0_check_file_budget(&m, &err) == ISP_EVAL_ERR_MISMATCH);
    CHECK_STR_EQ(err.message, "p0_budget:frame_bytes:arm_b");
    m.arm_b.stride_y = 16;
    m.rois[0].width = UINT32_MAX;
    m.rois[0].height = UINT32_MAX;
    CHECK(isp_eval_p0_check_file_budget(&m, &err) == ISP_EVAL_ERR_MISMATCH);
    CHECK_STR_EQ(err.message, "p0_budget:roi_pixels");
    return g_failures == 0 ? 0 : 1;
}
