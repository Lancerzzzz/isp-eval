/*
 * W8 report tests: summary.txt, metrics.csv, crop PPM generation and error
 * handling. Pure C11 + standard C library; test fixtures are written under
 * the CMake build directory (ISP_EVAL_REPORT_TEST_BINDIR).
 */
#include "isp_eval/isp_eval.h"

#include <errno.h>
#include <stdbool.h>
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

#ifndef ISP_EVAL_REPORT_TEST_BINDIR
#define ISP_EVAL_REPORT_TEST_BINDIR "."
#endif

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
        const char *actual_ = (actual);                                                              \
        const char *expected_ = (expected);                                                          \
        ++g_checks;                                                                                  \
        if (actual_ == NULL || expected_ == NULL || strcmp(actual_, expected_) != 0) {                \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: strings differ\n--- actual (%lu) ---\n%s\n--- expected (%lu) ---\n%s\n--- end ---\n", \
                    __FILE__, __LINE__, (unsigned long)(actual_ ? strlen(actual_) : 0),               \
                    actual_ ? actual_ : "(null)", (unsigned long)(expected_ ? strlen(expected_) : 0), \
                    expected_ ? expected_ : "(null)");                                                \
        }                                                                                            \
    } while (0)

#define CHECK_CONTAINS(haystack, needle)                                                             \
    do {                                                                                             \
        const char *hay_ = (haystack);                                                               \
        const char *needle_ = (needle);                                                              \
        ++g_checks;                                                                                  \
        if (hay_ == NULL || needle_ == NULL || strstr(hay_, needle_) == NULL) {                       \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: missing substring \"%s\"\n", __FILE__, __LINE__,            \
                    needle_ ? needle_ : "(null)");                                                   \
        }                                                                                            \
    } while (0)

/* ------------------------------------------------------------------------- */
/* Platform helpers (mkdir/rmdir/stat only; all paths stay inside build dir) */
/* ------------------------------------------------------------------------- */

static bool test_mkdir(const char *path)
{
#ifdef _WIN32
    if (_mkdir(path) == 0) {
        return true;
    }
#else
    if (mkdir(path, 0777) == 0) {
        return true;
    }
#endif
    return false;
}

static bool test_path_is_dir(const char *path)
{
#ifdef _WIN32
    struct _stat st;
    return _stat(path, &st) == 0 && (st.st_mode & _S_IFDIR) != 0;
#else
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

static bool test_path_exists(const char *path)
{
#ifdef _WIN32
    struct _stat st;
    return _stat(path, &st) == 0;
#else
    struct stat st;
    return stat(path, &st) == 0;
#endif
}

static bool test_rmdir(const char *path)
{
#ifdef _WIN32
    return _rmdir(path) == 0;
#else
    return rmdir(path) == 0;
#endif
}

static bool join_test_path(char *dst, size_t cap, const char *base, const char *leaf)
{
    size_t base_len = strlen(base);
    size_t leaf_len = strlen(leaf);

    if (base_len + leaf_len + 2 > cap) {
        return false;
    }
    memcpy(dst, base, base_len);
    dst[base_len] = '/';
    memcpy(dst + base_len + 1, leaf, leaf_len + 1);
    return true;
}

static void copy_str(char *dst, size_t cap, const char *src)
{
    size_t i = 0;

    if (cap == 0) {
        return;
    }
    while (src[i] != '\0' && i + 1 < cap) {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = '\0';
}

static void str_init(char *buf, size_t cap)
{
    if (cap > 0) {
        buf[0] = '\0';
    }
}

static void str_append(char *buf, size_t cap, const char *text)
{
    size_t len = strlen(buf);
    size_t add = strlen(text);

    if (len + add + 1 > cap) {
        return;
    }
    memcpy(buf + len, text, add + 1);
}

static bool write_bytes(const char *path, const void *data, size_t len)
{
    FILE *f = fopen(path, "wb");
    bool ok;

    if (f == NULL) {
        return false;
    }
    ok = len == 0 || fwrite(data, 1, len, f) == len;
    if (fclose(f) != 0) {
        ok = false;
    }
    return ok;
}

static bool read_bytes(const char *path, uint8_t **out_data, size_t *out_len)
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
    data[(size_t)length] = 0;
    *out_data = data;
    *out_len = (size_t)length;
    return true;
}

static bool read_text_file(const char *path, char **out_text)
{
    uint8_t *data = NULL;
    size_t len = 0;

    if (!read_bytes(path, &data, &len)) {
        return false;
    }
    *out_text = (char *)data;
    return true;
}

static bool write_text_file(const char *path, const char *text)
{
    return write_bytes(path, text, strlen(text));
}

/* ------------------------------------------------------------------------- */
/* Manifest / result helpers                                                 */
/* ------------------------------------------------------------------------- */

typedef struct nv12_geo {
    uint32_t width;
    uint32_t height;
    uint32_t frames;
    uint32_t stride_y;
    uint32_t stride_uv;
    isp_eval_yuv_range range;
    isp_eval_yuv_matrix matrix;
} nv12_geo;

static size_t nv12_frame_bytes(const nv12_geo *geo)
{
    return (size_t)geo->stride_y * (size_t)geo->height +
           (size_t)geo->stride_uv * (size_t)(geo->height / 2u);
}

static void fill_nv12_frame(uint8_t *frame, const nv12_geo *geo, uint32_t frame_index, uint32_t seed_a,
                            uint32_t seed_b)
{
    uint8_t *yplane = frame;
    uint8_t *uvplane = frame + (size_t)geo->stride_y * (size_t)geo->height;
    uint32_t x;
    uint32_t y;

    for (y = 0; y < geo->height; ++y) {
        for (x = 0; x < geo->width; ++x) {
            uint32_t v = seed_a * 37u + frame_index * 41u + x * 7u + y * 13u;
            yplane[(size_t)y * geo->stride_y + x] = (uint8_t)(16u + (v % 220u));
        }
        for (x = geo->width; x < geo->stride_y; ++x) {
            yplane[(size_t)y * geo->stride_y + x] = 0xEBu; /* ignored row padding */
        }
    }
    for (y = 0; y < geo->height / 2u; ++y) {
        for (x = 0; x < geo->width; x += 2u) {
            uint32_t cx = x / 2u;
            uint32_t vu = seed_b * 23u + frame_index * 31u + cx * 19u + y * 17u;
            uint32_t vv = seed_b * 29u + frame_index * 13u + cx * 11u + y * 37u;
            uint8_t *uv = uvplane + (size_t)y * geo->stride_uv + x;
            uv[0] = (uint8_t)(16u + (vu % 210u));
            uv[1] = (uint8_t)(16u + (vv % 210u));
        }
        for (x = geo->width; x < geo->stride_uv; ++x) {
            uvplane[(size_t)y * geo->stride_uv + x] = 0xCDu; /* ignored row padding */
        }
    }
}

static uint8_t *build_nv12_data(const nv12_geo *geo, uint32_t seed_a, uint32_t seed_b, size_t *out_len)
{
    size_t frame_bytes = nv12_frame_bytes(geo);
    size_t total = frame_bytes * (size_t)geo->frames;
    uint8_t *data = (uint8_t *)malloc(total == 0 ? 1 : total);
    uint32_t f;

    if (data == NULL) {
        return NULL;
    }
    for (f = 0; f < geo->frames; ++f) {
        fill_nv12_frame(data + (size_t)f * frame_bytes, geo, f, seed_a, seed_b);
    }
    *out_len = total;
    return data;
}

static void make_nv12_view(const uint8_t *data, const nv12_geo *geo, uint32_t frame_index, isp_eval_frame_view *view)
{
    size_t frame_bytes = nv12_frame_bytes(geo);
    const uint8_t *frame = data + (size_t)frame_index * frame_bytes;

    memset(view, 0, sizeof(*view));
    view->format = ISP_EVAL_PIX_NV12;
    view->width = geo->width;
    view->height = geo->height;
    view->data[0] = frame;
    view->data[1] = frame + (size_t)geo->stride_y * (size_t)geo->height;
    view->stride[0] = geo->stride_y;
    view->stride[1] = geo->stride_uv;
    view->range = geo->range;
    view->matrix = geo->matrix;
}

static void set_nv12_spec(isp_eval_source_spec *spec, const char *path, const nv12_geo *geo)
{
    memset(spec, 0, sizeof(*spec));
    copy_str(spec->path, sizeof(spec->path), path);
    spec->format = ISP_EVAL_PIX_NV12;
    spec->width = geo->width;
    spec->height = geo->height;
    spec->frames = geo->frames;
    spec->stride_y = geo->stride_y;
    spec->stride_uv = geo->stride_uv;
    spec->range = geo->range;
    spec->matrix = geo->matrix;
}

static void set_ppm_spec(isp_eval_source_spec *spec, const char *path, uint32_t width, uint32_t height)
{
    memset(spec, 0, sizeof(*spec));
    copy_str(spec->path, sizeof(spec->path), path);
    spec->format = ISP_EVAL_PIX_RGB24;
    spec->width = width;
    spec->height = height;
    spec->frames = 1;
    spec->stride_y = width * 3u;
    spec->stride_uv = 0;
    spec->range = ISP_EVAL_RANGE_FULL;
    spec->matrix = ISP_EVAL_MATRIX_RGB;
}

static void init_manifest(isp_eval_manifest *manifest, isp_eval_module module, isp_eval_provenance provenance,
                          const char *case_id)
{
    memset(manifest, 0, sizeof(*manifest));
    manifest->schema_version = 1;
    manifest->provenance = provenance;
    copy_str(manifest->case_id, sizeof(manifest->case_id), case_id);
    manifest->module = module;
    copy_str(manifest->scene, sizeof(manifest->scene), "dark_shelf");
    copy_str(manifest->source_id, sizeof(manifest->source_id), "src:real/run1");
    copy_str(manifest->source_frames, sizeof(manifest->source_frames), "frames 0-2");
    copy_str(manifest->exposure_group, sizeof(manifest->exposure_group), "single");
    copy_str(manifest->arm_a_config, sizeof(manifest->arm_a_config), "3dnr=off");
    copy_str(manifest->arm_b_config, sizeof(manifest->arm_b_config), "3dnr=on;strength=medium");
    manifest->switch_confirmed = true;
    manifest->start_frame = 0;
    manifest->frame_count = 1;
    manifest->warmup_frames = 0;
}

static void add_roi(isp_eval_manifest *manifest, const char *name, uint32_t x, uint32_t y, uint32_t width,
                    uint32_t height, isp_eval_roi_role role)
{
    isp_eval_roi *roi;

    if (manifest->roi_count >= ISP_EVAL_MAX_ROIS) {
        CHECK(false);
        return;
    }
    roi = &manifest->rois[manifest->roi_count++];
    memset(roi, 0, sizeof(*roi));
    copy_str(roi->name, sizeof(roi->name), name);
    roi->x = x;
    roi->y = y;
    roi->width = width;
    roi->height = height;
    roi->role = role;
}

static void finalize_result(isp_eval_module_result *result)
{
    isp_eval_error err;
    isp_eval_error_clear(&err);
    ++g_checks;
    if (isp_eval_module_result_finalize(result, &err) != ISP_EVAL_OK) {
        ++g_failures;
        fprintf(stderr, "FAIL finalize: %s\n", err.message);
    }
}

static void build_improved_result(isp_eval_module module, isp_eval_module_result *result)
{
    isp_eval_metric_result *metric;

    isp_eval_module_result_init(result, module);
    metric = isp_eval_module_result_add_metric(result, "noise_rms", "noise RMS", ISP_EVAL_METRIC_ROLE_TARGET,
                                                ISP_EVAL_DIR_LOWER_IS_BETTER, "code");
    CHECK(metric != NULL);
    if (metric != NULL) {
        isp_eval_metric_set_valid(metric, 12.5, 10.25);
    }
    metric = isp_eval_module_result_add_metric(result, "mtf50", "MTF50", ISP_EVAL_METRIC_ROLE_TARGET,
                                                ISP_EVAL_DIR_HIGHER_IS_BETTER, "cycles/px");
    CHECK(metric != NULL);
    if (metric != NULL) {
        isp_eval_metric_set_valid(metric, 0.3333333333333333, 0.6666666666666666);
    }
    metric = isp_eval_module_result_add_metric(result, "trail", "trail score", ISP_EVAL_METRIC_ROLE_SIDE_EFFECT,
                                                ISP_EVAL_DIR_LOWER_IS_BETTER, "ratio");
    CHECK(metric != NULL);
    if (metric != NULL) {
        isp_eval_metric_set_valid(metric, 0.5, 0.25);
    }
    result->target_outcome = ISP_EVAL_OUTCOME_IMPROVED;
    isp_eval_module_result_set_side_effect(result, ISP_EVAL_SIDE_EFFECT_CLEAN, "guard region clean");
    finalize_result(result);
}

/* ------------------------------------------------------------------------- */
/* PPM output verification helpers                                           */
/* ------------------------------------------------------------------------- */

static bool parse_u32_field(const uint8_t *data, size_t len, size_t *pos, char terminator, uint32_t *out)
{
    uint64_t value = 0;
    size_t start = *pos;

    while (*pos < len && data[*pos] >= '0' && data[*pos] <= '9') {
        value = value * 10u + (uint64_t)(data[*pos] - '0');
        if (value > 0xFFFFFFFFull) {
            return false;
        }
        ++(*pos);
    }
    if (*pos == start || *pos >= len || data[*pos] != terminator) {
        return false;
    }
    ++(*pos);
    *out = (uint32_t)value;
    return true;
}

/* Strict check: header must be exactly "P6\n<w> <h>\n255\n" + payload. */
static bool parse_output_ppm(const uint8_t *data, size_t len, uint32_t *out_width, uint32_t *out_height,
                             size_t *out_payload_offset)
{
    size_t pos;
    uint32_t width = 0;
    uint32_t height = 0;
    uint64_t need;

    if (len < 6 || data[0] != 'P' || data[1] != '6' || data[2] != '\n') {
        return false;
    }
    pos = 3;
    if (!parse_u32_field(data, len, &pos, ' ', &width)) {
        return false;
    }
    if (!parse_u32_field(data, len, &pos, '\n', &height)) {
        return false;
    }
    if (pos + 4 > len || memcmp(data + pos, "255\n", 4) != 0) {
        return false;
    }
    pos += 4;
    if (width == 0 || height == 0) {
        return false;
    }
    need = (uint64_t)width * (uint64_t)height * 3u;
    if (need != (uint64_t)(len - pos)) {
        return false;
    }
    *out_width = width;
    *out_height = height;
    *out_payload_offset = pos;
    return true;
}

static bool load_ppm(const char *path, uint32_t *out_width, uint32_t *out_height, uint8_t **out_payload,
                     size_t *out_payload_len)
{
    uint8_t *data = NULL;
    size_t len = 0;
    size_t offset = 0;
    uint8_t *payload;

    if (!read_bytes(path, &data, &len)) {
        return false;
    }
    if (!parse_output_ppm(data, len, out_width, out_height, &offset)) {
        free(data);
        return false;
    }
    payload = (uint8_t *)malloc(len - offset);
    if (payload == NULL) {
        free(data);
        return false;
    }
    memcpy(payload, data + offset, len - offset);
    free(data);
    *out_payload = payload;
    *out_payload_len = len - offset;
    return true;
}

static bool check_crop_ppm(const char *path, uint32_t exp_width, uint32_t exp_height, uint8_t **out_payload)
{
    uint32_t width = 0;
    uint32_t height = 0;
    size_t payload_len = 0;
    uint8_t *payload = NULL;
    bool ok;

    ok = load_ppm(path, &width, &height, &payload, &payload_len);
    CHECK(ok);
    if (!ok) {
        return false;
    }
    CHECK(width == exp_width);
    CHECK(height == exp_height);
    CHECK(payload_len == (size_t)exp_width * (size_t)exp_height * 3u);
    if (out_payload != NULL) {
        *out_payload = payload;
    } else {
        free(payload);
    }
    return ok;
}

static void check_ab_and_diff(const uint8_t *off, const uint8_t *on, const uint8_t *ab, const uint8_t *diff,
                              uint32_t width, uint32_t height)
{
    uint32_t ab_width = 2u * width + 4u;
    uint32_t x;
    uint32_t y;

    for (y = 0; y < height; ++y) {
        for (x = 0; x < width * 3u; ++x) {
            uint8_t a = off[(size_t)y * width * 3u + x];
            uint8_t b = on[(size_t)y * width * 3u + x];
            uint8_t expected_diff = (uint8_t)(a >= b ? (a - b) : (b - a));
            CHECK(diff[(size_t)y * width * 3u + x] == expected_diff);
            CHECK(ab[(size_t)y * ab_width * 3u + x] == a);
            CHECK(ab[(size_t)y * ab_width * 3u + width * 3u + 12u + x] == b);
        }
        for (x = 0; x < 12u; ++x) {
            CHECK(ab[(size_t)y * ab_width * 3u + width * 3u + x] == 128u);
        }
    }
}

static void cleanup_report_dir(const char *out_dir, const char *const *roi_names, size_t roi_count)
{
    static const char *const suffixes[4] = {"_off.ppm", "_on.ppm", "_ab.ppm", "_diff.ppm"};
    char crops[1024];
    char path[1024];
    char fname[128];
    size_t i;
    size_t k;

    if (join_test_path(crops, sizeof(crops), out_dir, "crops")) {
        for (i = 0; i < roi_count; ++i) {
            for (k = 0; k < 4; ++k) {
                size_t len = strlen(roi_names[i]);
                copy_str(fname, sizeof(fname), roi_names[i]);
                copy_str(fname + len, sizeof(fname) - len, suffixes[k]);
                if (join_test_path(path, sizeof(path), crops, fname)) {
                    (void)remove(path);
                }
            }
        }
        (void)test_rmdir(crops);
    }
    if (join_test_path(path, sizeof(path), out_dir, "summary.txt")) {
        (void)remove(path);
    }
    if (join_test_path(path, sizeof(path), out_dir, "metrics.csv")) {
        (void)remove(path);
    }
    (void)test_rmdir(out_dir);
}

/* ------------------------------------------------------------------------- */
/* Test: summary + CSV + crops basic real_device case                        */
/* ------------------------------------------------------------------------- */

static void test_summary(void)
{
    const char *const rois[] = {"wall", "moving"};
    char work[1024];
    char out_dir[1024];
    char path_a[1024];
    char path_b[1024];
    char summary_path[1024];
    char csv_path[1024];
    char *summary = NULL;
    char *csv = NULL;
    char expected_summary[8192];
    char expected_csv[4096];
    nv12_geo geo;
    uint8_t *data_a = NULL;
    uint8_t *data_b = NULL;
    size_t len_a = 0;
    size_t len_b = 0;
    isp_eval_manifest manifest;
    isp_eval_module_result result;
    isp_eval_report_options options;
    isp_eval_error err;
    isp_eval_status status;

    CHECK(join_test_path(work, sizeof(work), ISP_EVAL_REPORT_TEST_BINDIR, "w_report_summary"));
    CHECK(test_mkdir(work) || test_path_is_dir(work));
    CHECK(join_test_path(out_dir, sizeof(out_dir), work, "out"));
    CHECK(join_test_path(path_a, sizeof(path_a), work, "a.nv12"));
    CHECK(join_test_path(path_b, sizeof(path_b), work, "b.nv12"));
    cleanup_report_dir(out_dir, rois, 2);

    geo.width = 8;
    geo.height = 6;
    geo.frames = 3;
    geo.stride_y = 12;
    geo.stride_uv = 10;
    geo.range = ISP_EVAL_RANGE_LIMITED;
    geo.matrix = ISP_EVAL_MATRIX_BT709;
    data_a = build_nv12_data(&geo, 1, 2, &len_a);
    data_b = build_nv12_data(&geo, 4, 7, &len_b);
    CHECK(data_a != NULL);
    CHECK(data_b != NULL);
    if (data_a == NULL || data_b == NULL) {
        free(data_a);
        free(data_b);
        return;
    }
    CHECK(write_bytes(path_a, data_a, len_a));
    CHECK(write_bytes(path_b, data_b, len_b));

    init_manifest(&manifest, ISP_EVAL_MODULE_3DNR, ISP_EVAL_PROVENANCE_REAL_DEVICE, "case_3dnr_basic");
    set_nv12_spec(&manifest.arm_a, path_a, &geo);
    set_nv12_spec(&manifest.arm_b, path_b, &geo);
    manifest.start_frame = 0;
    manifest.frame_count = 1;
    manifest.warmup_frames = 0;
    add_roi(&manifest, "wall", 0, 0, 4, 3, ISP_EVAL_ROI_PRIMARY);
    add_roi(&manifest, "moving", 4, 0, 4, 3, ISP_EVAL_ROI_GUARD);
    build_improved_result(ISP_EVAL_MODULE_3DNR, &result);

    options.output_dir = out_dir;
    options.crop_frame_offset = 0;
    isp_eval_error_clear(&err);
    status = isp_eval_report_write(&manifest, &result, &options, "isp-eval 0.1.0+git.test", &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(err.status == ISP_EVAL_OK);

    CHECK(join_test_path(summary_path, sizeof(summary_path), out_dir, "summary.txt"));
    CHECK(join_test_path(csv_path, sizeof(csv_path), out_dir, "metrics.csv"));
    CHECK(read_text_file(summary_path, &summary));
    CHECK(read_text_file(csv_path, &csv));
    if (summary != NULL) {
        str_init(expected_summary, sizeof(expected_summary));
        str_append(expected_summary, sizeof(expected_summary),
                   "case_id: case_3dnr_basic\n"
                   "module: 3dnr\n"
                   "scene: dark_shelf\n"
                   "provenance: real_device\n"
                   "data_note: real device ISP output comparison\n"
                   "source_id: src:real/run1\n"
                   "source_frames: frames 0-2\n"
                   "exposure_group: single\n"
                   "arm_a_config: 3dnr=off\n"
                   "arm_b_config: 3dnr=on;strength=medium\n"
                   "switch_confirmed: yes\n"
                   "evaluator_version: isp-eval 0.1.0+git.test\n"
                   "contract_version: 1\n"
                   "verdict: improved\n"
                   "verdict_reason: target_improved\n"
                   "side_effect: clean\n"
                   "side_effect_note: guard region clean\n"
                   "crop_frame_offset: 0\n"
                   "metrics:\n"
                   "metric: noise_rms | noise RMS | role=target | direction=lower_is_better | unit=code | "
                   "a=12.5 | b=10.25 | delta=-2.25 | valid=true | reason=-\n"
                   "metric: mtf50 | MTF50 | role=target | direction=higher_is_better | unit=cycles/px | "
                   "a=0.333333 | b=0.666667 | delta=0.333333 | valid=true | reason=-\n"
                   "metric: trail | trail score | role=side_effect | direction=lower_is_better | unit=ratio | "
                   "a=0.5 | b=0.25 | delta=-0.25 | valid=true | reason=-\n"
                   "crops:\n"
                   "crop: wall off=crops/wall_off.ppm on=crops/wall_on.ppm ab=crops/wall_ab.ppm "
                   "diff=crops/wall_diff.ppm\n"
                   "crop: moving off=crops/moving_off.ppm on=crops/moving_on.ppm ab=crops/moving_ab.ppm "
                   "diff=crops/moving_diff.ppm\n");
        CHECK_STR_EQ(summary, expected_summary);
        CHECK(strchr(summary, '\r') == NULL);
    }
    if (csv != NULL) {
        str_init(expected_csv, sizeof(expected_csv));
        str_append(expected_csv, sizeof(expected_csv),
                   "module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason\n"
                   "3dnr,noise_rms,noise RMS,target,lower_is_better,code,12.5,10.25,-2.25,true,\n"
                   "3dnr,mtf50,MTF50,target,higher_is_better,cycles/px,0.333333,0.666667,0.333333,true,\n"
                   "3dnr,trail,trail score,side_effect,lower_is_better,ratio,0.5,0.25,-0.25,true,\n");
        CHECK_STR_EQ(csv, expected_csv);
        CHECK(strchr(csv, '\r') == NULL);
        CHECK(!((unsigned char)csv[0] == 0xEFu && (unsigned char)csv[1] == 0xBBu && (unsigned char)csv[2] == 0xBFu));
    }

    /* Verify the generated crops have exact contract dimensions. */
    {
        char crop_path[1024];
        uint8_t *payload = NULL;
        CHECK(join_test_path(crop_path, sizeof(crop_path), out_dir, "crops/wall_off.ppm"));
        CHECK(check_crop_ppm(crop_path, 4, 3, &payload));
        free(payload);
        CHECK(join_test_path(crop_path, sizeof(crop_path), out_dir, "crops/wall_ab.ppm"));
        CHECK(check_crop_ppm(crop_path, 12, 3, NULL));
        CHECK(join_test_path(crop_path, sizeof(crop_path), out_dir, "crops/wall_diff.ppm"));
        CHECK(check_crop_ppm(crop_path, 4, 3, NULL));
        CHECK(join_test_path(crop_path, sizeof(crop_path), out_dir, "crops/moving_on.ppm"));
        CHECK(check_crop_ppm(crop_path, 4, 3, NULL));
    }

    free(summary);
    free(csv);
    free(data_a);
    free(data_b);
    cleanup_report_dir(out_dir, rois, 2);
    (void)remove(path_a);
    (void)remove(path_b);
    (void)test_rmdir(work);
}

/* ------------------------------------------------------------------------- */
/* Test: synthetic vs real, unverified reasons, missing evidence             */
/* ------------------------------------------------------------------------- */

static void test_evidence(void)
{
    const char *const rois[] = {"wall"};
    char work[1024];
    char path_a[1024];
    char path_b[1024];
    char out_synth[1024];
    char out_missing[1024];
    char out_invalid[1024];
    char summary_path[1024];
    char csv_path[1024];
    char *text = NULL;
    nv12_geo geo;
    uint8_t *data_a = NULL;
    uint8_t *data_b = NULL;
    size_t len_a = 0;
    size_t len_b = 0;
    isp_eval_manifest manifest;
    isp_eval_module_result result;
    isp_eval_report_options options;
    isp_eval_error err;
    isp_eval_status status;
    isp_eval_metric_result *metric;

    CHECK(join_test_path(work, sizeof(work), ISP_EVAL_REPORT_TEST_BINDIR, "w_report_evidence"));
    CHECK(test_mkdir(work) || test_path_is_dir(work));
    CHECK(join_test_path(path_a, sizeof(path_a), work, "a.nv12"));
    CHECK(join_test_path(path_b, sizeof(path_b), work, "b.nv12"));
    CHECK(join_test_path(out_synth, sizeof(out_synth), work, "out_synth"));
    CHECK(join_test_path(out_missing, sizeof(out_missing), work, "out_missing"));
    CHECK(join_test_path(out_invalid, sizeof(out_invalid), work, "out_invalid"));
    cleanup_report_dir(out_synth, rois, 1);
    cleanup_report_dir(out_missing, rois, 1);
    cleanup_report_dir(out_invalid, rois, 1);

    geo.width = 4;
    geo.height = 2;
    geo.frames = 2;
    geo.stride_y = 6;
    geo.stride_uv = 6;
    geo.range = ISP_EVAL_RANGE_LIMITED;
    geo.matrix = ISP_EVAL_MATRIX_BT709;
    data_a = build_nv12_data(&geo, 3, 5, &len_a);
    data_b = build_nv12_data(&geo, 8, 1, &len_b);
    CHECK(data_a != NULL && data_b != NULL);
    if (data_a == NULL || data_b == NULL) {
        free(data_a);
        free(data_b);
        return;
    }
    CHECK(write_bytes(path_a, data_a, len_a));
    CHECK(write_bytes(path_b, data_b, len_b));

    /* Synthetic self-check, switch not confirmed, target metric invalid. */
    init_manifest(&manifest, ISP_EVAL_MODULE_CCM, ISP_EVAL_PROVENANCE_SYNTHETIC_SELFCHECK, "synth_ccm_case");
    set_nv12_spec(&manifest.arm_a, path_a, &geo);
    set_nv12_spec(&manifest.arm_b, path_b, &geo);
    manifest.switch_confirmed = false;
    add_roi(&manifest, "wall", 0, 0, 4, 2, ISP_EVAL_ROI_PRIMARY);
    isp_eval_module_result_init(&result, ISP_EVAL_MODULE_CCM);
    metric = isp_eval_module_result_add_metric(&result, "gray_bias", "gray bias", ISP_EVAL_METRIC_ROLE_TARGET,
                                                ISP_EVAL_DIR_LOWER_IS_BETTER, "deltaE");
    CHECK(metric != NULL);
    if (metric != NULL) {
        isp_eval_metric_set_invalid(metric, "missing_reference:color_chart");
    }
    isp_eval_module_result_set_side_effect(&result, ISP_EVAL_SIDE_EFFECT_UNMEASURED, "");
    isp_eval_module_result_set_unverified(&result, "switch_not_confirmed");
    finalize_result(&result);
    CHECK(result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    CHECK(strcmp(result.side_effect_note, "not_measured") == 0);

    options.output_dir = out_synth;
    options.crop_frame_offset = 0;
    isp_eval_error_clear(&err);
    status = isp_eval_report_write(&manifest, &result, &options, "v1", &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(join_test_path(summary_path, sizeof(summary_path), out_synth, "summary.txt"));
    CHECK(join_test_path(csv_path, sizeof(csv_path), out_synth, "metrics.csv"));
    CHECK(read_text_file(summary_path, &text));
    if (text != NULL) {
        CHECK_CONTAINS(text, "provenance: synthetic_selfcheck\n");
        CHECK_CONTAINS(text,
                       "data_note: synthetic self-check only; does not validate a real ISP or real-device image "
                       "quality\n");
        CHECK_CONTAINS(text, "switch_confirmed: no\n");
        CHECK_CONTAINS(text, "verdict: unverified\n");
        CHECK_CONTAINS(text, "verdict_reason: switch_not_confirmed\n");
        CHECK_CONTAINS(text, "side_effect: unmeasured\n");
        CHECK_CONTAINS(text, "side_effect_note: not_measured\n");
        CHECK_CONTAINS(text,
                       "metric: gray_bias | gray bias | role=target | direction=lower_is_better | unit=deltaE | "
                       "a=n/a | b=n/a | delta=n/a | valid=false | reason=missing_reference:color_chart\n");
        CHECK(!strstr(text, "data_note: real device ISP output comparison"));
        free(text);
        text = NULL;
    }
    CHECK(read_text_file(csv_path, &text));
    if (text != NULL) {
        CHECK_STR_EQ(text,
                     "module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason\n"
                     "ccm,gray_bias,gray bias,target,lower_is_better,deltaE,,,,false,"
                     "missing_reference:color_chart\n");
        free(text);
        text = NULL;
    }
    cleanup_report_dir(out_synth, rois, 1);

    /* Improved target but side effect unmeasured -> unverified, never improved. */
    init_manifest(&manifest, ISP_EVAL_MODULE_3DNR, ISP_EVAL_PROVENANCE_REAL_DEVICE, "missing_side_case");
    set_nv12_spec(&manifest.arm_a, path_a, &geo);
    set_nv12_spec(&manifest.arm_b, path_b, &geo);
    manifest.switch_confirmed = true;
    add_roi(&manifest, "wall", 0, 0, 4, 2, ISP_EVAL_ROI_PRIMARY);
    isp_eval_module_result_init(&result, ISP_EVAL_MODULE_3DNR);
    metric = isp_eval_module_result_add_metric(&result, "noise_rms", "noise RMS", ISP_EVAL_METRIC_ROLE_TARGET,
                                                ISP_EVAL_DIR_LOWER_IS_BETTER, "code");
    CHECK(metric != NULL);
    if (metric != NULL) {
        isp_eval_metric_set_valid(metric, 10.0, 5.0);
    }
    result.target_outcome = ISP_EVAL_OUTCOME_IMPROVED;
    isp_eval_module_result_set_side_effect(&result, ISP_EVAL_SIDE_EFFECT_UNMEASURED, "");
    finalize_result(&result);
    CHECK(result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    options.output_dir = out_missing;
    options.crop_frame_offset = 0;
    isp_eval_error_clear(&err);
    status = isp_eval_report_write(&manifest, &result, &options, "v2", &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(join_test_path(summary_path, sizeof(summary_path), out_missing, "summary.txt"));
    CHECK(read_text_file(summary_path, &text));
    if (text != NULL) {
        CHECK_CONTAINS(text, "verdict: unverified\n");
        CHECK_CONTAINS(text, "verdict_reason: side_effect_not_measured\n");
        CHECK_CONTAINS(text, "side_effect: unmeasured\n");
        CHECK_CONTAINS(text, "metric: noise_rms | noise RMS | role=target | direction=lower_is_better | unit=code | "
                             "a=10 | b=5 | delta=-5 | valid=true | reason=-\n");
        CHECK(!strstr(text, "verdict: improved\n"));
        free(text);
        text = NULL;
    }
    cleanup_report_dir(out_missing, rois, 1);

    /* Invalid target metric without preset reason gets a detailed finalize reason. */
    init_manifest(&manifest, ISP_EVAL_MODULE_ALSC, ISP_EVAL_PROVENANCE_REAL_DEVICE, "invalid_target_case");
    set_nv12_spec(&manifest.arm_a, path_a, &geo);
    set_nv12_spec(&manifest.arm_b, path_b, &geo);
    manifest.switch_confirmed = true;
    add_roi(&manifest, "wall", 0, 0, 4, 2, ISP_EVAL_ROI_PRIMARY);
    isp_eval_module_result_init(&result, ISP_EVAL_MODULE_ALSC);
    metric = isp_eval_module_result_add_metric(&result, "corner_bias", "corner bias", ISP_EVAL_METRIC_ROLE_TARGET,
                                                ISP_EVAL_DIR_LOWER_IS_BETTER, "deltaE");
    CHECK(metric != NULL);
    if (metric != NULL) {
        isp_eval_metric_set_invalid(metric, "missing_roi:corner_tl");
    }
    isp_eval_module_result_set_side_effect(&result, ISP_EVAL_SIDE_EFFECT_UNMEASURED, "");
    finalize_result(&result);
    CHECK(result.verdict == ISP_EVAL_VERDICT_UNVERIFIED);
    options.output_dir = out_invalid;
    options.crop_frame_offset = 0;
    isp_eval_error_clear(&err);
    status = isp_eval_report_write(&manifest, &result, &options, "v3", &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(join_test_path(summary_path, sizeof(summary_path), out_invalid, "summary.txt"));
    CHECK(join_test_path(csv_path, sizeof(csv_path), out_invalid, "metrics.csv"));
    CHECK(read_text_file(summary_path, &text));
    if (text != NULL) {
        CHECK_CONTAINS(text, "verdict: unverified\n");
        CHECK_CONTAINS(text,
                       "verdict_reason: target_metric_invalid: corner_bias: missing_roi:corner_tl\n");
        CHECK_CONTAINS(text,
                       "metric: corner_bias | corner bias | role=target | direction=lower_is_better | unit=deltaE | "
                       "a=n/a | b=n/a | delta=n/a | valid=false | reason=missing_roi:corner_tl\n");
        free(text);
        text = NULL;
    }
    CHECK(read_text_file(csv_path, &text));
    if (text != NULL) {
        CHECK_CONTAINS(text, "alsc,corner_bias,corner bias,target,lower_is_better,deltaE,,,,false,"
                             "missing_roi:corner_tl\n");
        free(text);
        text = NULL;
    }
    cleanup_report_dir(out_invalid, rois, 1);

    free(data_a);
    free(data_b);
    (void)remove(path_a);
    (void)remove(path_b);
    (void)test_rmdir(work);
}

/* ------------------------------------------------------------------------- */
/* Test: CSV RFC4180 escaping and summary line sanitisation                  */
/* ------------------------------------------------------------------------- */

static void test_csv(void)
{
    const char *const rois[] = {"wall"};
    char work[1024];
    char out_dir[1024];
    char path_a[1024];
    char path_b[1024];
    char summary_path[1024];
    char csv_path[1024];
    char *summary = NULL;
    char *csv = NULL;
    char expected_csv[4096];
    nv12_geo geo;
    uint8_t *data_a = NULL;
    uint8_t *data_b = NULL;
    size_t len_a = 0;
    size_t len_b = 0;
    isp_eval_manifest manifest;
    isp_eval_module_result result;
    isp_eval_report_options options;
    isp_eval_error err;
    isp_eval_status status;
    isp_eval_metric_result *metric;
    size_t newline_count = 0;
    size_t i;

    CHECK(join_test_path(work, sizeof(work), ISP_EVAL_REPORT_TEST_BINDIR, "w_report_csv"));
    CHECK(test_mkdir(work) || test_path_is_dir(work));
    CHECK(join_test_path(out_dir, sizeof(out_dir), work, "out"));
    CHECK(join_test_path(path_a, sizeof(path_a), work, "a.nv12"));
    CHECK(join_test_path(path_b, sizeof(path_b), work, "b.nv12"));
    cleanup_report_dir(out_dir, rois, 1);

    geo.width = 4;
    geo.height = 2;
    geo.frames = 1;
    geo.stride_y = 4;
    geo.stride_uv = 4;
    geo.range = ISP_EVAL_RANGE_LIMITED;
    geo.matrix = ISP_EVAL_MATRIX_BT709;
    data_a = build_nv12_data(&geo, 1, 6, &len_a);
    data_b = build_nv12_data(&geo, 4, 2, &len_b);
    CHECK(data_a != NULL && data_b != NULL);
    if (data_a == NULL || data_b == NULL) {
        free(data_a);
        free(data_b);
        return;
    }
    CHECK(write_bytes(path_a, data_a, len_a));
    CHECK(write_bytes(path_b, data_b, len_b));

    init_manifest(&manifest, ISP_EVAL_MODULE_3DNR, ISP_EVAL_PROVENANCE_REAL_DEVICE, "csv_case");
    set_nv12_spec(&manifest.arm_a, path_a, &geo);
    set_nv12_spec(&manifest.arm_b, path_b, &geo);
    add_roi(&manifest, "wall", 0, 0, 4, 2, ISP_EVAL_ROI_PRIMARY);

    isp_eval_module_result_init(&result, ISP_EVAL_MODULE_3DNR);
    metric = isp_eval_module_result_add_metric(&result, "gray_bias", "gray, \"bias\"", ISP_EVAL_METRIC_ROLE_TARGET,
                                                ISP_EVAL_DIR_LOWER_IS_BETTER, "dB");
    CHECK(metric != NULL);
    if (metric != NULL) {
        isp_eval_metric_set_valid(metric, 12.5, 10.25);
    }
    metric = isp_eval_module_result_add_metric(&result, "side_metric", "line1\nline2 \"q\", x",
                                                ISP_EVAL_METRIC_ROLE_SIDE_EFFECT, ISP_EVAL_DIR_NONE, "px");
    CHECK(metric != NULL);
    if (metric != NULL) {
        isp_eval_metric_set_invalid(metric, "bad, \"why\"\r\nline2");
    }
    result.target_outcome = ISP_EVAL_OUTCOME_IMPROVED;
    isp_eval_module_result_set_side_effect(&result, ISP_EVAL_SIDE_EFFECT_CLEAN, "checked");
    finalize_result(&result);

    options.output_dir = out_dir;
    options.crop_frame_offset = 0;
    isp_eval_error_clear(&err);
    status = isp_eval_report_write(&manifest, &result, &options, "v1", &err);
    CHECK(status == ISP_EVAL_OK);

    CHECK(join_test_path(csv_path, sizeof(csv_path), out_dir, "metrics.csv"));
    CHECK(join_test_path(summary_path, sizeof(summary_path), out_dir, "summary.txt"));
    CHECK(read_text_file(csv_path, &csv));
    if (csv != NULL) {
        str_init(expected_csv, sizeof(expected_csv));
        str_append(expected_csv, sizeof(expected_csv),
                   "module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason\n"
                   "3dnr,gray_bias,\"gray, \"\"bias\"\"\",target,lower_is_better,dB,12.5,10.25,-2.25,true,\n"
                   "3dnr,side_metric,\"line1\nline2 \"\"q\"\", x\",side_effect,none,px,,,,false,"
                   "\"bad, \"\"why\"\"\r\nline2\"\n");
        CHECK_STR_EQ(csv, expected_csv);
        CHECK(!((unsigned char)csv[0] == 0xEFu && (unsigned char)csv[1] == 0xBBu && (unsigned char)csv[2] == 0xBFu));
        free(csv);
        csv = NULL;
    }
    CHECK(read_text_file(summary_path, &summary));
    if (summary != NULL) {
        CHECK_CONTAINS(summary,
                       "metric: gray_bias | gray, \"bias\" | role=target | direction=lower_is_better | unit=dB | "
                       "a=12.5 | b=10.25 | delta=-2.25 | valid=true | reason=-\n");
        CHECK_CONTAINS(summary,
                       "metric: side_metric | line1 line2 \"q\", x | role=side_effect | direction=none | unit=px | "
                       "a=n/a | b=n/a | delta=n/a | valid=false | reason=bad, \"why\"  line2\n");
        for (i = 0; summary[i] != '\0'; ++i) {
            if (summary[i] == '\n') {
                ++newline_count;
            }
        }
        /* 18 frozen lines + "metrics:" + 2 metrics + "crops:" + 1 crop line. */
        CHECK(newline_count == 23);
        CHECK(strchr(summary, '\r') == NULL);
        free(summary);
        summary = NULL;
    }

    free(data_a);
    free(data_b);
    cleanup_report_dir(out_dir, rois, 1);
    (void)remove(path_a);
    (void)remove(path_b);
    (void)test_rmdir(work);
}

/* ------------------------------------------------------------------------- */
/* Test: NV12 crops, absolute frame selection, chroma alignment, strides     */
/* ------------------------------------------------------------------------- */

static void check_nv12_crop_case(const char *out_dir, const uint8_t *data_a, const uint8_t *data_b,
                                 const nv12_geo *geo, uint32_t expected_frame, uint32_t roi_x, uint32_t roi_y,
                                 uint32_t roi_w, uint32_t roi_h, const char *roi_name)
{
    isp_eval_frame_view view_a;
    isp_eval_frame_view view_b;
    isp_eval_error err;
    uint8_t *expected_off = NULL;
    uint8_t *expected_on = NULL;
    uint8_t *expected_diff = NULL;
    size_t expected_bytes = (size_t)roi_w * (size_t)roi_h * 3u;
    uint32_t row_stride = roi_w * 3u;
    char crops_dir[1024];
    char crop_path[1024];
    char fname[128];
    uint8_t *off = NULL;
    uint8_t *on = NULL;
    uint8_t *ab = NULL;
    uint8_t *diff = NULL;
    uint32_t ab_width = 2u * roi_w + 4u;
    size_t x;

    make_nv12_view(data_a, geo, expected_frame, &view_a);
    make_nv12_view(data_b, geo, expected_frame, &view_b);
    expected_off = (uint8_t *)malloc(expected_bytes);
    expected_on = (uint8_t *)malloc(expected_bytes);
    expected_diff = (uint8_t *)malloc(expected_bytes);
    CHECK(expected_off != NULL && expected_on != NULL && expected_diff != NULL);
    if (expected_off == NULL || expected_on == NULL || expected_diff == NULL) {
        free(expected_off);
        free(expected_on);
        free(expected_diff);
        return;
    }
    isp_eval_error_clear(&err);
    CHECK(isp_eval_frame_to_rgb8(&view_a, roi_x, roi_y, roi_w, roi_h, expected_off, row_stride, &err) ==
          ISP_EVAL_OK);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_frame_to_rgb8(&view_b, roi_x, roi_y, roi_w, roi_h, expected_on, row_stride, &err) ==
          ISP_EVAL_OK);
    for (x = 0; x < expected_bytes; ++x) {
        uint8_t a = expected_off[x];
        uint8_t b = expected_on[x];
        expected_diff[x] = (uint8_t)(a >= b ? (a - b) : (b - a));
    }
    CHECK(join_test_path(crops_dir, sizeof(crops_dir), out_dir, "crops"));

    /* off.ppm */
    copy_str(fname, sizeof(fname), roi_name);
    copy_str(fname + strlen(fname), sizeof(fname) - strlen(fname), "_off.ppm");
    CHECK(join_test_path(crop_path, sizeof(crop_path), crops_dir, fname));
    {
        uint32_t w = 0;
        uint32_t h = 0;
        size_t payload_len = 0;
        CHECK(load_ppm(crop_path, &w, &h, &off, &payload_len));
        CHECK(w == roi_w);
        CHECK(h == roi_h);
        CHECK(payload_len == expected_bytes);
        CHECK(off != NULL && memcmp(off, expected_off, expected_bytes) == 0);
    }

    /* on.ppm */
    copy_str(fname, sizeof(fname), roi_name);
    copy_str(fname + strlen(fname), sizeof(fname) - strlen(fname), "_on.ppm");
    CHECK(join_test_path(crop_path, sizeof(crop_path), crops_dir, fname));
    {
        uint32_t w = 0;
        uint32_t h = 0;
        size_t payload_len = 0;
        CHECK(load_ppm(crop_path, &w, &h, &on, &payload_len));
        CHECK(w == roi_w);
        CHECK(h == roi_h);
        CHECK(payload_len == expected_bytes);
        CHECK(on != NULL && memcmp(on, expected_on, expected_bytes) == 0);
    }

    /* ab.ppm */
    copy_str(fname, sizeof(fname), roi_name);
    copy_str(fname + strlen(fname), sizeof(fname) - strlen(fname), "_ab.ppm");
    CHECK(join_test_path(crop_path, sizeof(crop_path), crops_dir, fname));
    {
        uint32_t w = 0;
        uint32_t h = 0;
        size_t payload_len = 0;
        CHECK(load_ppm(crop_path, &w, &h, &ab, &payload_len));
        CHECK(w == ab_width);
        CHECK(h == roi_h);
        CHECK(payload_len == (size_t)ab_width * (size_t)roi_h * 3u);
    }

    /* diff.ppm */
    copy_str(fname, sizeof(fname), roi_name);
    copy_str(fname + strlen(fname), sizeof(fname) - strlen(fname), "_diff.ppm");
    CHECK(join_test_path(crop_path, sizeof(crop_path), crops_dir, fname));
    {
        uint32_t w = 0;
        uint32_t h = 0;
        size_t payload_len = 0;
        CHECK(load_ppm(crop_path, &w, &h, &diff, &payload_len));
        CHECK(w == roi_w);
        CHECK(h == roi_h);
        CHECK(payload_len == expected_bytes);
        CHECK(diff != NULL && memcmp(diff, expected_diff, expected_bytes) == 0);
    }

    if (off != NULL && on != NULL && ab != NULL && diff != NULL) {
        check_ab_and_diff(off, on, ab, diff, roi_w, roi_h);
    }

    free(off);
    free(on);
    free(ab);
    free(diff);
    free(expected_off);
    free(expected_on);
    free(expected_diff);
}

static void test_crops_nv12(void)
{
    const char *const rois[] = {"wall", "edge"};
    char work[1024];
    char out_zero[1024];
    char out_one[1024];
    char path_a[1024];
    char path_b[1024];
    char summary_path[1024];
    char *summary = NULL;
    nv12_geo geo;
    uint8_t *data_a = NULL;
    uint8_t *data_b = NULL;
    size_t len_a = 0;
    size_t len_b = 0;
    isp_eval_manifest manifest;
    isp_eval_module_result result;
    isp_eval_report_options options;
    isp_eval_error err;
    isp_eval_status status;

    CHECK(join_test_path(work, sizeof(work), ISP_EVAL_REPORT_TEST_BINDIR, "w_report_crops_nv12"));
    CHECK(test_mkdir(work) || test_path_is_dir(work));
    CHECK(join_test_path(out_zero, sizeof(out_zero), work, "out0"));
    CHECK(join_test_path(out_one, sizeof(out_one), work, "out1"));
    CHECK(join_test_path(path_a, sizeof(path_a), work, "a.nv12"));
    CHECK(join_test_path(path_b, sizeof(path_b), work, "b.nv12"));
    cleanup_report_dir(out_zero, rois, 2);
    cleanup_report_dir(out_one, rois, 2);

    geo.width = 8;
    geo.height = 6;
    geo.frames = 5;
    geo.stride_y = 12; /* padded rows: report must respect stride */
    geo.stride_uv = 10;
    geo.range = ISP_EVAL_RANGE_LIMITED;
    geo.matrix = ISP_EVAL_MATRIX_BT709;
    data_a = build_nv12_data(&geo, 1, 2, &len_a);
    data_b = build_nv12_data(&geo, 4, 7, &len_b);
    CHECK(data_a != NULL && data_b != NULL);
    if (data_a == NULL || data_b == NULL) {
        free(data_a);
        free(data_b);
        return;
    }
    CHECK(write_bytes(path_a, data_a, len_a));
    CHECK(write_bytes(path_b, data_b, len_b));

    init_manifest(&manifest, ISP_EVAL_MODULE_3DNR, ISP_EVAL_PROVENANCE_REAL_DEVICE, "crop_nv12_case");
    set_nv12_spec(&manifest.arm_a, path_a, &geo);
    set_nv12_spec(&manifest.arm_b, path_b, &geo);
    manifest.start_frame = 2;
    manifest.frame_count = 2;
    manifest.warmup_frames = 2;
    add_roi(&manifest, "wall", 1, 1, 3, 2, ISP_EVAL_ROI_PRIMARY); /* odd x/y chroma alignment */
    add_roi(&manifest, "edge", 4, 2, 4, 4, ISP_EVAL_ROI_GUARD);
    build_improved_result(ISP_EVAL_MODULE_3DNR, &result);

    /* offset 0 -> absolute frame start_frame=2 (not warmup frame 0/1). */
    options.output_dir = out_zero;
    options.crop_frame_offset = 0;
    isp_eval_error_clear(&err);
    status = isp_eval_report_write(&manifest, &result, &options, "v1", &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(join_test_path(summary_path, sizeof(summary_path), out_zero, "summary.txt"));
    CHECK(read_text_file(summary_path, &summary));
    if (summary != NULL) {
        CHECK_CONTAINS(summary, "crop_frame_offset: 0\n");
        CHECK_CONTAINS(summary, "crop: wall off=crops/wall_off.ppm on=crops/wall_on.ppm ab=crops/wall_ab.ppm "
                                "diff=crops/wall_diff.ppm\n");
        CHECK_CONTAINS(summary, "crop: edge off=crops/edge_off.ppm on=crops/edge_on.ppm ab=crops/edge_ab.ppm "
                                "diff=crops/edge_diff.ppm\n");
        free(summary);
        summary = NULL;
    }
    check_nv12_crop_case(out_zero, data_a, data_b, &geo, 2, 1, 1, 3, 2, "wall");
    check_nv12_crop_case(out_zero, data_a, data_b, &geo, 2, 4, 2, 4, 4, "edge");

    /* offset 1 -> absolute frame start_frame + 1 = 3. */
    options.output_dir = out_one;
    options.crop_frame_offset = 1;
    isp_eval_error_clear(&err);
    status = isp_eval_report_write(&manifest, &result, &options, "v1", &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(join_test_path(summary_path, sizeof(summary_path), out_one, "summary.txt"));
    CHECK(read_text_file(summary_path, &summary));
    if (summary != NULL) {
        CHECK_CONTAINS(summary, "crop_frame_offset: 1\n");
        free(summary);
        summary = NULL;
    }
    check_nv12_crop_case(out_one, data_a, data_b, &geo, 3, 1, 1, 3, 2, "wall");
    check_nv12_crop_case(out_one, data_a, data_b, &geo, 3, 4, 2, 4, 4, "edge");

    free(data_a);
    free(data_b);
    cleanup_report_dir(out_zero, rois, 2);
    cleanup_report_dir(out_one, rois, 2);
    (void)remove(path_a);
    (void)remove(path_b);
    (void)test_rmdir(work);
}

/* ------------------------------------------------------------------------- */
/* Test: PPM RGB24 crops pass through unchanged                              */
/* ------------------------------------------------------------------------- */

static void test_crops_ppm(void)
{
    const char *const rois[] = {"chart", "corner"};
    char work[1024];
    char out_dir[1024];
    char path_a[1024];
    char path_b[1024];
    char summary_path[1024];
    char *summary = NULL;
    const uint32_t width = 4;
    const uint32_t height = 3;
    uint8_t rgb_a[4 * 3 * 3];
    uint8_t rgb_b[4 * 3 * 3];
    uint8_t file_a[128];
    uint8_t file_b[128];
    size_t header_len;
    size_t x;
    uint32_t w = 0;
    uint32_t h = 0;
    uint8_t *off = NULL;
    uint8_t *on = NULL;
    uint8_t *ab = NULL;
    uint8_t *diff = NULL;
    size_t payload_len = 0;
    char crop_path[1024];
    isp_eval_manifest manifest;
    isp_eval_module_result result;
    isp_eval_report_options options;
    isp_eval_error err;
    isp_eval_status status;
    size_t i;

    CHECK(join_test_path(work, sizeof(work), ISP_EVAL_REPORT_TEST_BINDIR, "w_report_crops_ppm"));
    CHECK(test_mkdir(work) || test_path_is_dir(work));
    CHECK(join_test_path(out_dir, sizeof(out_dir), work, "out"));
    CHECK(join_test_path(path_a, sizeof(path_a), work, "a.ppm"));
    CHECK(join_test_path(path_b, sizeof(path_b), work, "b.ppm"));
    cleanup_report_dir(out_dir, rois, 2);

    for (i = 0; i < sizeof(rgb_a); ++i) {
        rgb_a[i] = (uint8_t)((i * 17u + 3u) & 0xFFu);
        rgb_b[i] = (uint8_t)((i * 31u + 90u) & 0xFFu);
    }
    memcpy(file_a, "P6\n4 3\n255\n", 11);
    memcpy(file_a + 11, rgb_a, sizeof(rgb_a));
    memcpy(file_b, "P6\n4 3\n255\n", 11);
    memcpy(file_b + 11, rgb_b, sizeof(rgb_b));
    header_len = 11;
    CHECK(write_bytes(path_a, file_a, header_len + sizeof(rgb_a)));
    CHECK(write_bytes(path_b, file_b, header_len + sizeof(rgb_b)));

    init_manifest(&manifest, ISP_EVAL_MODULE_CCM, ISP_EVAL_PROVENANCE_REAL_DEVICE, "crop_ppm_case");
    set_ppm_spec(&manifest.arm_a, path_a, width, height);
    set_ppm_spec(&manifest.arm_b, path_b, width, height);
    manifest.start_frame = 0;
    manifest.frame_count = 1;
    manifest.warmup_frames = 0;
    add_roi(&manifest, "chart", 1, 1, 2, 2, ISP_EVAL_ROI_PRIMARY);
    add_roi(&manifest, "corner", 3, 0, 1, 3, ISP_EVAL_ROI_GUARD);
    build_improved_result(ISP_EVAL_MODULE_CCM, &result);

    options.output_dir = out_dir;
    options.crop_frame_offset = 0;
    isp_eval_error_clear(&err);
    status = isp_eval_report_write(&manifest, &result, &options, "ppm-v1", &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(join_test_path(summary_path, sizeof(summary_path), out_dir, "summary.txt"));
    CHECK(read_text_file(summary_path, &summary));
    if (summary != NULL) {
        CHECK_CONTAINS(summary, "crop: chart off=crops/chart_off.ppm on=crops/chart_on.ppm "
                                "ab=crops/chart_ab.ppm diff=crops/chart_diff.ppm\n");
        CHECK_CONTAINS(summary, "crop: corner off=crops/corner_off.ppm on=crops/corner_on.ppm "
                                "ab=crops/corner_ab.ppm diff=crops/corner_diff.ppm\n");
        free(summary);
        summary = NULL;
    }

    /* chart ROI: x=1,y=1,w=2,h=2 -> expected raw RGB bytes from source maps. */
    {
        uint8_t exp_off[2 * 2 * 3];
        uint8_t exp_on[2 * 2 * 3];
        for (i = 0; i < 2; ++i) {
            for (x = 0; x < 2; ++x) {
                size_t src = (size_t)(1 + i) * (size_t)width * 3u + (size_t)(1 + x) * 3u;
                size_t dst = (i * 2u + x) * 3u;
                memcpy(exp_off + dst, rgb_a + src, 3);
                memcpy(exp_on + dst, rgb_b + src, 3);
            }
        }
        CHECK(join_test_path(crop_path, sizeof(crop_path), out_dir, "crops/chart_off.ppm"));
        CHECK(load_ppm(crop_path, &w, &h, &off, &payload_len));
        CHECK(w == 2 && h == 2 && payload_len == sizeof(exp_off));
        CHECK(off != NULL && memcmp(off, exp_off, sizeof(exp_off)) == 0);
        CHECK(join_test_path(crop_path, sizeof(crop_path), out_dir, "crops/chart_on.ppm"));
        CHECK(load_ppm(crop_path, &w, &h, &on, &payload_len));
        CHECK(w == 2 && h == 2 && payload_len == sizeof(exp_on));
        CHECK(on != NULL && memcmp(on, exp_on, sizeof(exp_on)) == 0);
        CHECK(join_test_path(crop_path, sizeof(crop_path), out_dir, "crops/chart_ab.ppm"));
        CHECK(load_ppm(crop_path, &w, &h, &ab, &payload_len));
        CHECK(w == 8 && h == 2 && payload_len == 8u * 2u * 3u);
        CHECK(join_test_path(crop_path, sizeof(crop_path), out_dir, "crops/chart_diff.ppm"));
        CHECK(load_ppm(crop_path, &w, &h, &diff, &payload_len));
        CHECK(w == 2 && h == 2 && payload_len == sizeof(exp_off));
        if (off != NULL && on != NULL && ab != NULL && diff != NULL) {
            check_ab_and_diff(off, on, ab, diff, 2, 2);
        }
        free(off);
        free(on);
        free(ab);
        free(diff);
        off = on = ab = diff = NULL;
    }

    /* corner ROI: x=3,y=0,w=1,h=3. */
    CHECK(join_test_path(crop_path, sizeof(crop_path), out_dir, "crops/corner_ab.ppm"));
    CHECK(load_ppm(crop_path, &w, &h, &ab, &payload_len));
    CHECK(w == 6 && h == 3 && payload_len == 6u * 3u * 3u);
    free(ab);
    CHECK(join_test_path(crop_path, sizeof(crop_path), out_dir, "crops/corner_off.ppm"));
    CHECK(load_ppm(crop_path, &w, &h, &off, &payload_len));
    CHECK(w == 1 && h == 3 && payload_len == 9);
    if (off != NULL) {
        for (i = 0; i < 3; ++i) {
            size_t src = (size_t)i * width * 3u + 3u * 3u;
            CHECK(memcmp(off + i * 3u, rgb_a + src, 3) == 0);
        }
    }
    free(off);

    cleanup_report_dir(out_dir, rois, 2);
    (void)remove(path_a);
    (void)remove(path_b);
    (void)test_rmdir(work);
}

/* ------------------------------------------------------------------------- */
/* Test: crop error handling (missing source, mismatch, bad ROI, writes)     */
/* ------------------------------------------------------------------------- */

static void test_crop_errors(void)
{
    const char *const rois_wall[] = {"wall"};
    const char *const rois_ok_bad[] = {"ok", "bad"};
    const char *const rois_wall_guard[] = {"wall", "guard"};
    char work[1024];
    char path_a[1024];
    char path_b[1024];
    char missing_path[1024];
    char out1[1024];
    char out2[1024];
    char out3[1024];
    char out4[1024];
    char out5[1024];
    char out6[1024];
    char summary_path[1024];
    char csv_path[1024];
    char crops_path[1024];
    char blocker_path[1024];
    char *text = NULL;
    nv12_geo geo_a;
    nv12_geo geo_b;
    uint8_t *data_a = NULL;
    uint8_t *data_b = NULL;
    size_t len_a = 0;
    size_t len_b = 0;
    isp_eval_manifest manifest;
    isp_eval_module_result result;
    isp_eval_report_options options;
    isp_eval_error err;
    isp_eval_status status;
    isp_eval_metric_result *metric;

    CHECK(join_test_path(work, sizeof(work), ISP_EVAL_REPORT_TEST_BINDIR, "w_report_crop_errors"));
    CHECK(test_mkdir(work) || test_path_is_dir(work));
    CHECK(join_test_path(path_a, sizeof(path_a), work, "a.nv12"));
    CHECK(join_test_path(path_b, sizeof(path_b), work, "b.nv12"));
    CHECK(join_test_path(missing_path, sizeof(missing_path), work, "does_not_exist.nv12"));
    CHECK(join_test_path(out1, sizeof(out1), work, "out_source_missing"));
    CHECK(join_test_path(out2, sizeof(out2), work, "out_ab_mismatch"));
    CHECK(join_test_path(out3, sizeof(out3), work, "out_roi_bounds"));
    CHECK(join_test_path(out4, sizeof(out4), work, "out_crops_blocked"));
    CHECK(join_test_path(out5, sizeof(out5), work, "out_crop_file_blocked"));
    CHECK(join_test_path(out6, sizeof(out6), work, "out_frame_out_of_range"));
    cleanup_report_dir(out1, rois_wall, 1);
    cleanup_report_dir(out2, rois_wall, 1);
    cleanup_report_dir(out3, rois_ok_bad, 2);
    cleanup_report_dir(out4, rois_wall, 1);
    cleanup_report_dir(out6, rois_wall, 1);

    geo_a.width = 8;
    geo_a.height = 6;
    geo_a.frames = 2;
    geo_a.stride_y = 8;
    geo_a.stride_uv = 8;
    geo_a.range = ISP_EVAL_RANGE_LIMITED;
    geo_a.matrix = ISP_EVAL_MATRIX_BT709;
    geo_b = geo_a;
    geo_b.range = ISP_EVAL_RANGE_FULL;
    data_a = build_nv12_data(&geo_a, 1, 2, &len_a);
    data_b = build_nv12_data(&geo_a, 5, 3, &len_b);
    CHECK(data_a != NULL && data_b != NULL);
    if (data_a == NULL || data_b == NULL) {
        free(data_a);
        free(data_b);
        return;
    }
    CHECK(write_bytes(path_a, data_a, len_a));
    CHECK(write_bytes(path_b, data_b, len_b));

    /* 1) arm_a file missing: summary/metrics still written, OK + crop_error. */
    init_manifest(&manifest, ISP_EVAL_MODULE_3DNR, ISP_EVAL_PROVENANCE_REAL_DEVICE, "missing_source_case");
    set_nv12_spec(&manifest.arm_a, missing_path, &geo_a);
    set_nv12_spec(&manifest.arm_b, path_b, &geo_a);
    add_roi(&manifest, "wall", 0, 0, 4, 3, ISP_EVAL_ROI_PRIMARY);
    isp_eval_module_result_init(&result, ISP_EVAL_MODULE_3DNR);
    metric = isp_eval_module_result_add_metric(&result, "noise", "noise", ISP_EVAL_METRIC_ROLE_TARGET,
                                                ISP_EVAL_DIR_LOWER_IS_BETTER, "code");
    CHECK(metric != NULL);
    if (metric != NULL) {
        isp_eval_metric_set_valid(metric, 1.0, 1.0);
    }
    isp_eval_module_result_set_side_effect(&result, ISP_EVAL_SIDE_EFFECT_UNMEASURED, "");
    isp_eval_module_result_set_unverified(&result, "source_open_failed: arm_a");
    finalize_result(&result);
    options.output_dir = out1;
    options.crop_frame_offset = 0;
    isp_eval_error_clear(&err);
    status = isp_eval_report_write(&manifest, &result, &options, "v1", &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(join_test_path(summary_path, sizeof(summary_path), out1, "summary.txt"));
    CHECK(join_test_path(csv_path, sizeof(csv_path), out1, "metrics.csv"));
    CHECK(read_text_file(summary_path, &text));
    if (text != NULL) {
        CHECK_CONTAINS(text, "verdict: unverified\n");
        CHECK_CONTAINS(text, "verdict_reason: source_open_failed: arm_a\n");
        CHECK_CONTAINS(text, "crops:\n");
        CHECK_CONTAINS(text, "crop_error: ");
        CHECK(strstr(text, "crop: ") == NULL);
        free(text);
        text = NULL;
    }
    CHECK(read_text_file(csv_path, &text));
    if (text != NULL) {
        CHECK_CONTAINS(text, "module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason\n");
        CHECK_CONTAINS(text, "3dnr,noise,noise,target,lower_is_better,code,1,1,0,true,\n");
        free(text);
        text = NULL;
    }
    CHECK(join_test_path(crops_path, sizeof(crops_path), out1, "crops/wall_off.ppm"));
    CHECK(!test_path_exists(crops_path));
    cleanup_report_dir(out1, rois_wall, 1);

    /* 2) A/B source metadata mismatch (range): OK + crop_error. */
    init_manifest(&manifest, ISP_EVAL_MODULE_3DNR, ISP_EVAL_PROVENANCE_REAL_DEVICE, "ab_mismatch_case");
    set_nv12_spec(&manifest.arm_a, path_a, &geo_a);
    set_nv12_spec(&manifest.arm_b, path_b, &geo_b);
    add_roi(&manifest, "wall", 0, 0, 4, 3, ISP_EVAL_ROI_PRIMARY);
    build_improved_result(ISP_EVAL_MODULE_3DNR, &result);
    options.output_dir = out2;
    options.crop_frame_offset = 0;
    isp_eval_error_clear(&err);
    status = isp_eval_report_write(&manifest, &result, &options, "v1", &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(join_test_path(summary_path, sizeof(summary_path), out2, "summary.txt"));
    CHECK(read_text_file(summary_path, &text));
    if (text != NULL) {
        CHECK_CONTAINS(text, "crop_error: ab_mismatch: range");
        CHECK(strstr(text, "crop: ") == NULL);
        free(text);
        text = NULL;
    }
    CHECK(join_test_path(csv_path, sizeof(csv_path), out2, "metrics.csv"));
    CHECK(test_path_exists(csv_path));
    cleanup_report_dir(out2, rois_wall, 1);

    /* 3) Mixed valid ROI + out-of-bounds ROI: good crop line + crop_error line. */
    init_manifest(&manifest, ISP_EVAL_MODULE_3DNR, ISP_EVAL_PROVENANCE_REAL_DEVICE, "roi_bounds_case");
    set_nv12_spec(&manifest.arm_a, path_a, &geo_a);
    set_nv12_spec(&manifest.arm_b, path_b, &geo_a);
    add_roi(&manifest, "ok", 0, 0, 3, 2, ISP_EVAL_ROI_PRIMARY);
    add_roi(&manifest, "bad", 7, 0, 2, 2, ISP_EVAL_ROI_GUARD);
    build_improved_result(ISP_EVAL_MODULE_3DNR, &result);
    options.output_dir = out3;
    options.crop_frame_offset = 0;
    isp_eval_error_clear(&err);
    status = isp_eval_report_write(&manifest, &result, &options, "v1", &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(join_test_path(summary_path, sizeof(summary_path), out3, "summary.txt"));
    CHECK(read_text_file(summary_path, &text));
    if (text != NULL) {
        CHECK_CONTAINS(text, "crop: ok off=crops/ok_off.ppm on=crops/ok_on.ppm ab=crops/ok_ab.ppm "
                             "diff=crops/ok_diff.ppm\n");
        CHECK_CONTAINS(text, "crop_error: bad: invalid_roi: ");
        CHECK(strstr(text, "crop: bad ") == NULL);
        free(text);
        text = NULL;
    }
    CHECK(join_test_path(crops_path, sizeof(crops_path), out3, "crops/ok_off.ppm"));
    CHECK(check_crop_ppm(crops_path, 3, 2, NULL));
    CHECK(join_test_path(crops_path, sizeof(crops_path), out3, "crops/ok_ab.ppm"));
    CHECK(check_crop_ppm(crops_path, 10, 2, NULL));
    CHECK(join_test_path(crops_path, sizeof(crops_path), out3, "crops/bad_off.ppm"));
    CHECK(!test_path_exists(crops_path));
    cleanup_report_dir(out3, rois_ok_bad, 2);

    /* 4) crops path blocked by a regular file: OK + crop_error, summary/metrics written. */
    init_manifest(&manifest, ISP_EVAL_MODULE_3DNR, ISP_EVAL_PROVENANCE_REAL_DEVICE, "crops_blocked_case");
    set_nv12_spec(&manifest.arm_a, path_a, &geo_a);
    set_nv12_spec(&manifest.arm_b, path_b, &geo_a);
    add_roi(&manifest, "wall", 0, 0, 4, 3, ISP_EVAL_ROI_PRIMARY);
    build_improved_result(ISP_EVAL_MODULE_3DNR, &result);
    CHECK(test_mkdir(out4) || test_path_is_dir(out4));
    CHECK(join_test_path(blocker_path, sizeof(blocker_path), out4, "crops"));
    CHECK(write_text_file(blocker_path, "not a directory"));
    options.output_dir = out4;
    options.crop_frame_offset = 0;
    isp_eval_error_clear(&err);
    status = isp_eval_report_write(&manifest, &result, &options, "v1", &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(join_test_path(summary_path, sizeof(summary_path), out4, "summary.txt"));
    CHECK(join_test_path(csv_path, sizeof(csv_path), out4, "metrics.csv"));
    CHECK(read_text_file(summary_path, &text));
    if (text != NULL) {
        CHECK_CONTAINS(text, "crop_error: crops path exists and is not a directory\n");
        CHECK(strstr(text, "crop: ") == NULL);
        free(text);
        text = NULL;
    }
    CHECK(test_path_exists(csv_path));
    (void)remove(blocker_path);
    cleanup_report_dir(out4, rois_wall, 1);

    /* 5) crop file write blocked by a directory: per-ROI error, other ROI still written. */
    init_manifest(&manifest, ISP_EVAL_MODULE_3DNR, ISP_EVAL_PROVENANCE_REAL_DEVICE, "crop_write_blocked_case");
    set_nv12_spec(&manifest.arm_a, path_a, &geo_a);
    set_nv12_spec(&manifest.arm_b, path_b, &geo_a);
    add_roi(&manifest, "wall", 0, 0, 4, 3, ISP_EVAL_ROI_PRIMARY);
    add_roi(&manifest, "guard", 4, 0, 4, 3, ISP_EVAL_ROI_GUARD);
    build_improved_result(ISP_EVAL_MODULE_3DNR, &result);
    CHECK(join_test_path(blocker_path, sizeof(blocker_path), out5, "crops/wall_off.ppm"));
    (void)test_rmdir(blocker_path);
    cleanup_report_dir(out5, rois_wall_guard, 2);
    CHECK(test_mkdir(out5) || test_path_is_dir(out5));
    CHECK(join_test_path(crops_path, sizeof(crops_path), out5, "crops"));
    CHECK(test_mkdir(crops_path) || test_path_is_dir(crops_path));
    CHECK(join_test_path(blocker_path, sizeof(blocker_path), crops_path, "wall_off.ppm"));
    CHECK(test_mkdir(blocker_path) || test_path_is_dir(blocker_path));
    options.output_dir = out5;
    options.crop_frame_offset = 0;
    isp_eval_error_clear(&err);
    status = isp_eval_report_write(&manifest, &result, &options, "v1", &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(join_test_path(summary_path, sizeof(summary_path), out5, "summary.txt"));
    CHECK(read_text_file(summary_path, &text));
    if (text != NULL) {
        CHECK_CONTAINS(text, "crop_error: wall: cannot write crop PPM files\n");
        CHECK_CONTAINS(text, "crop: guard off=crops/guard_off.ppm on=crops/guard_on.ppm ab=crops/guard_ab.ppm "
                             "diff=crops/guard_diff.ppm\n");
        CHECK(strstr(text, "crop: wall ") == NULL);
        free(text);
        text = NULL;
    }
    CHECK(join_test_path(crops_path, sizeof(crops_path), out5, "crops/guard_off.ppm"));
    CHECK(check_crop_ppm(crops_path, 4, 3, NULL));
    CHECK(join_test_path(crops_path, sizeof(crops_path), out5, "crops/wall_on.ppm"));
    CHECK(!test_path_exists(crops_path));
    (void)test_rmdir(blocker_path);
    cleanup_report_dir(out5, rois_wall_guard, 2);

    /* 6) crop target absolute frame beyond source frame count: crop_error, OK. */
    init_manifest(&manifest, ISP_EVAL_MODULE_3DNR, ISP_EVAL_PROVENANCE_REAL_DEVICE, "frame_range_case");
    set_nv12_spec(&manifest.arm_a, path_a, &geo_a);
    set_nv12_spec(&manifest.arm_b, path_b, &geo_a);
    manifest.start_frame = 5;
    manifest.frame_count = 1;
    manifest.warmup_frames = 0;
    add_roi(&manifest, "wall", 0, 0, 4, 3, ISP_EVAL_ROI_PRIMARY);
    build_improved_result(ISP_EVAL_MODULE_3DNR, &result);
    options.output_dir = out6;
    options.crop_frame_offset = 0;
    isp_eval_error_clear(&err);
    status = isp_eval_report_write(&manifest, &result, &options, "v1", &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(join_test_path(summary_path, sizeof(summary_path), out6, "summary.txt"));
    CHECK(read_text_file(summary_path, &text));
    if (text != NULL) {
        CHECK_CONTAINS(text, "crop_error: crop_frame_out_of_range: ");
        CHECK(strstr(text, "crop: ") == NULL);
        free(text);
        text = NULL;
    }
    CHECK(join_test_path(csv_path, sizeof(csv_path), out6, "metrics.csv"));
    CHECK(test_path_exists(csv_path));
    cleanup_report_dir(out6, rois_wall, 1);

    free(data_a);
    free(data_b);
    (void)remove(path_a);
    (void)remove(path_b);
    (void)test_rmdir(work);
}

/* ------------------------------------------------------------------------- */
/* Test: argument / path / ROI name validation and write failures            */
/* ------------------------------------------------------------------------- */

static void test_paths(void)
{
    const char *const rois_wall[] = {"wall"};
    char work[1024];
    char fixture_a[1024];
    char fixture_b[1024];
    char out_default[1024];
    char out_should_not_exist[1024];
    char out_missing_parent[1024];
    char out_is_file[1024];
    char out_summary_blocked[1024];
    char out_metrics_blocked[1024];
    char out_trailing[1024];
    char out_trailing_clean[1024];
    char path[1024];
    char path2[1024];
    char *text = NULL;
    nv12_geo geo;
    uint8_t *data_a = NULL;
    uint8_t *data_b = NULL;
    size_t len_a = 0;
    size_t len_b = 0;
    isp_eval_manifest manifest;
    isp_eval_manifest bad_manifest;
    isp_eval_module_result result;
    isp_eval_report_options options;
    isp_eval_error err;
    isp_eval_status status;

    CHECK(join_test_path(work, sizeof(work), ISP_EVAL_REPORT_TEST_BINDIR, "w_report_paths"));
    CHECK(test_mkdir(work) || test_path_is_dir(work));
    CHECK(join_test_path(fixture_a, sizeof(fixture_a), work, "a.nv12"));
    CHECK(join_test_path(fixture_b, sizeof(fixture_b), work, "b.nv12"));
    CHECK(join_test_path(out_default, sizeof(out_default), work, "out_default"));
    CHECK(join_test_path(out_should_not_exist, sizeof(out_should_not_exist), work, "should_not_exist"));
    CHECK(join_test_path(out_missing_parent, sizeof(out_missing_parent), work, "missing_parent/out"));
    CHECK(join_test_path(out_is_file, sizeof(out_is_file), work, "out_is_file"));
    CHECK(join_test_path(out_summary_blocked, sizeof(out_summary_blocked), work, "out_summary_blocked"));
    CHECK(join_test_path(out_metrics_blocked, sizeof(out_metrics_blocked), work, "out_metrics_blocked"));
    CHECK(join_test_path(out_trailing, sizeof(out_trailing), work, "out_trailing/"));
    CHECK(join_test_path(out_trailing_clean, sizeof(out_trailing_clean), work, "out_trailing"));
    cleanup_report_dir(out_default, rois_wall, 1);
    cleanup_report_dir(out_trailing_clean, rois_wall, 1);

    geo.width = 4;
    geo.height = 2;
    geo.frames = 1;
    geo.stride_y = 4;
    geo.stride_uv = 4;
    geo.range = ISP_EVAL_RANGE_LIMITED;
    geo.matrix = ISP_EVAL_MATRIX_BT709;
    data_a = build_nv12_data(&geo, 1, 2, &len_a);
    data_b = build_nv12_data(&geo, 3, 4, &len_b);
    CHECK(data_a != NULL && data_b != NULL);
    if (data_a == NULL || data_b == NULL) {
        free(data_a);
        free(data_b);
        return;
    }
    CHECK(write_bytes(fixture_a, data_a, len_a));
    CHECK(write_bytes(fixture_b, data_b, len_b));

    init_manifest(&manifest, ISP_EVAL_MODULE_3DNR, ISP_EVAL_PROVENANCE_REAL_DEVICE, "paths_case");
    set_nv12_spec(&manifest.arm_a, fixture_a, &geo);
    set_nv12_spec(&manifest.arm_b, fixture_b, &geo);
    add_roi(&manifest, "wall", 0, 0, 2, 2, ISP_EVAL_ROI_PRIMARY);
    build_improved_result(ISP_EVAL_MODULE_3DNR, &result);
    options.output_dir = out_should_not_exist;
    options.crop_frame_offset = 0;

    /* Invalid arguments must fail with INVALID_ARG and create nothing. */
    isp_eval_error_clear(&err);
    CHECK(isp_eval_report_write(NULL, &result, &options, "v1", &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(err.status == ISP_EVAL_ERR_INVALID_ARG && err.message[0] != '\0');

    isp_eval_error_clear(&err);
    CHECK(isp_eval_report_write(&manifest, NULL, &options, "v1", &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(err.status == ISP_EVAL_ERR_INVALID_ARG && err.message[0] != '\0');

    isp_eval_error_clear(&err);
    CHECK(isp_eval_report_write(&manifest, &result, NULL, "v1", &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(err.status == ISP_EVAL_ERR_INVALID_ARG);

    isp_eval_error_clear(&err);
    CHECK(isp_eval_report_write(&manifest, &result, &options, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(err.status == ISP_EVAL_ERR_INVALID_ARG);

    isp_eval_error_clear(&err);
    CHECK(isp_eval_report_write(&manifest, &result, &options, "", &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(err.status == ISP_EVAL_ERR_INVALID_ARG);

    {
        isp_eval_report_options bad_options = options;
        bad_options.output_dir = NULL;
        isp_eval_error_clear(&err);
        CHECK(isp_eval_report_write(&manifest, &result, &bad_options, "v1", &err) == ISP_EVAL_ERR_INVALID_ARG);
        CHECK(err.status == ISP_EVAL_ERR_INVALID_ARG);
        bad_options.output_dir = "";
        isp_eval_error_clear(&err);
        CHECK(isp_eval_report_write(&manifest, &result, &bad_options, "v1", &err) == ISP_EVAL_ERR_INVALID_ARG);
        CHECK(err.status == ISP_EVAL_ERR_INVALID_ARG);
        bad_options = options;
        bad_options.crop_frame_offset = 1; /* frame_count == 1 */
        isp_eval_error_clear(&err);
        CHECK(isp_eval_report_write(&manifest, &result, &bad_options, "v1", &err) == ISP_EVAL_ERR_INVALID_ARG);
        CHECK(err.status == ISP_EVAL_ERR_INVALID_ARG);
        bad_options.crop_frame_offset = 0xFFFFFFFFu;
        isp_eval_error_clear(&err);
        CHECK(isp_eval_report_write(&manifest, &result, &bad_options, "v1", &err) == ISP_EVAL_ERR_INVALID_ARG);
        CHECK(err.status == ISP_EVAL_ERR_INVALID_ARG);
    }
    {
        isp_eval_manifest zero_frames = manifest;
        zero_frames.frame_count = 0;
        isp_eval_error_clear(&err);
        CHECK(isp_eval_report_write(&zero_frames, &result, &options, "v1", &err) == ISP_EVAL_ERR_INVALID_ARG);
        CHECK(err.status == ISP_EVAL_ERR_INVALID_ARG);
    }
    {
        isp_eval_module_result too_many = result;
        too_many.metric_count = ISP_EVAL_MAX_METRICS + 1;
        isp_eval_error_clear(&err);
        CHECK(isp_eval_report_write(&manifest, &too_many, &options, "v1", &err) == ISP_EVAL_ERR_INVALID_ARG);
        CHECK(err.status == ISP_EVAL_ERR_INVALID_ARG);
    }
    {
        isp_eval_manifest too_many_rois = manifest;
        too_many_rois.roi_count = ISP_EVAL_MAX_ROIS + 1;
        isp_eval_error_clear(&err);
        CHECK(isp_eval_report_write(&too_many_rois, &result, &options, "v1", &err) == ISP_EVAL_ERR_INVALID_ARG);
        CHECK(err.status == ISP_EVAL_ERR_INVALID_ARG);
    }

    /* Invalid ROI names: path traversal, separators, spaces, dots, empty, unterminated. */
    bad_manifest = manifest;
    copy_str(bad_manifest.rois[0].name, sizeof(bad_manifest.rois[0].name), "../evil");
    isp_eval_error_clear(&err);
    CHECK(isp_eval_report_write(&bad_manifest, &result, &options, "v1", &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(err.status == ISP_EVAL_ERR_INVALID_ARG && err.message[0] != '\0');
    copy_str(bad_manifest.rois[0].name, sizeof(bad_manifest.rois[0].name), "a/b");
    isp_eval_error_clear(&err);
    CHECK(isp_eval_report_write(&bad_manifest, &result, &options, "v1", &err) == ISP_EVAL_ERR_INVALID_ARG);
    copy_str(bad_manifest.rois[0].name, sizeof(bad_manifest.rois[0].name), "a\\b");
    isp_eval_error_clear(&err);
    CHECK(isp_eval_report_write(&bad_manifest, &result, &options, "v1", &err) == ISP_EVAL_ERR_INVALID_ARG);
    copy_str(bad_manifest.rois[0].name, sizeof(bad_manifest.rois[0].name), "bad name");
    isp_eval_error_clear(&err);
    CHECK(isp_eval_report_write(&bad_manifest, &result, &options, "v1", &err) == ISP_EVAL_ERR_INVALID_ARG);
    copy_str(bad_manifest.rois[0].name, sizeof(bad_manifest.rois[0].name), "a.b");
    isp_eval_error_clear(&err);
    CHECK(isp_eval_report_write(&bad_manifest, &result, &options, "v1", &err) == ISP_EVAL_ERR_INVALID_ARG);
    bad_manifest.rois[0].name[0] = '\0';
    isp_eval_error_clear(&err);
    CHECK(isp_eval_report_write(&bad_manifest, &result, &options, "v1", &err) == ISP_EVAL_ERR_INVALID_ARG);
    memset(bad_manifest.rois[0].name, 'a', sizeof(bad_manifest.rois[0].name));
    isp_eval_error_clear(&err);
    CHECK(isp_eval_report_write(&bad_manifest, &result, &options, "v1", &err) == ISP_EVAL_ERR_INVALID_ARG);
    bad_manifest = manifest;
    add_roi(&bad_manifest, "wall", 0, 0, 1, 1, ISP_EVAL_ROI_GUARD); /* duplicate name */
    isp_eval_error_clear(&err);
    CHECK(isp_eval_report_write(&bad_manifest, &result, &options, "v1", &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(err.status == ISP_EVAL_ERR_INVALID_ARG && err.message[0] != '\0');

    CHECK(!test_path_exists(out_should_not_exist));
    CHECK(join_test_path(path, sizeof(path), work, "evil_off.ppm"));
    CHECK(!test_path_exists(path));

    /* err == NULL must not crash. */
    CHECK(isp_eval_report_write(NULL, &result, &options, "v1", NULL) == ISP_EVAL_ERR_INVALID_ARG);

    /* Parent of output_dir missing: IO error and nothing created. */
    isp_eval_error_clear(&err);
    {
        isp_eval_report_options missing_parent_options = options;
        missing_parent_options.output_dir = out_missing_parent;
        status = isp_eval_report_write(&manifest, &result, &missing_parent_options, "v1", &err);
        CHECK(status == ISP_EVAL_ERR_IO);
        CHECK(err.status == ISP_EVAL_ERR_IO && err.message[0] != '\0');
    }
    CHECK(join_test_path(path, sizeof(path), work, "missing_parent"));
    CHECK(!test_path_exists(path));

    /* output_dir is an existing regular file: IO error, file untouched. */
    CHECK(write_text_file(out_is_file, "x"));
    isp_eval_error_clear(&err);
    {
        isp_eval_report_options file_options = options;
        file_options.output_dir = out_is_file;
        status = isp_eval_report_write(&manifest, &result, &file_options, "v1", &err);
        CHECK(status == ISP_EVAL_ERR_IO);
        CHECK(err.status == ISP_EVAL_ERR_IO && err.message[0] != '\0');
    }
    CHECK(test_path_exists(out_is_file) && !test_path_is_dir(out_is_file));
    (void)remove(out_is_file);

    /* summary.txt cannot be written (blocked by directory): must return IO, not OK. */
    CHECK(test_mkdir(out_summary_blocked) || test_path_is_dir(out_summary_blocked));
    CHECK(join_test_path(path, sizeof(path), out_summary_blocked, "summary.txt"));
    CHECK(test_mkdir(path) || test_path_is_dir(path));
    CHECK(join_test_path(path2, sizeof(path2), out_summary_blocked, "crops"));
    CHECK(write_text_file(path2, "block crops to keep setup small"));
    isp_eval_error_clear(&err);
    {
        isp_eval_report_options blocked_options = options;
        blocked_options.output_dir = out_summary_blocked;
        status = isp_eval_report_write(&manifest, &result, &blocked_options, "v1", &err);
        CHECK(status == ISP_EVAL_ERR_IO);
        CHECK(err.status == ISP_EVAL_ERR_IO && err.message[0] != '\0');
    }
    CHECK(join_test_path(path, sizeof(path), out_summary_blocked, "summary.txt"));
    CHECK(test_path_is_dir(path));
    (void)test_rmdir(path);
    CHECK(join_test_path(path2, sizeof(path2), out_summary_blocked, "crops"));
    (void)remove(path2);
    (void)test_rmdir(out_summary_blocked);

    /* metrics.csv cannot be written (blocked by directory): summary is written, IO returned. */
    CHECK(test_mkdir(out_metrics_blocked) || test_path_is_dir(out_metrics_blocked));
    CHECK(join_test_path(path, sizeof(path), out_metrics_blocked, "metrics.csv"));
    CHECK(test_mkdir(path) || test_path_is_dir(path));
    CHECK(join_test_path(path2, sizeof(path2), out_metrics_blocked, "crops"));
    CHECK(write_text_file(path2, "block crops to keep setup small"));
    isp_eval_error_clear(&err);
    {
        isp_eval_report_options blocked_options = options;
        blocked_options.output_dir = out_metrics_blocked;
        status = isp_eval_report_write(&manifest, &result, &blocked_options, "v1", &err);
        CHECK(status == ISP_EVAL_ERR_IO);
        CHECK(err.status == ISP_EVAL_ERR_IO && err.message[0] != '\0');
    }
    CHECK(join_test_path(path, sizeof(path), out_metrics_blocked, "summary.txt"));
    CHECK(test_path_exists(path) && !test_path_is_dir(path));
    CHECK(read_text_file(path, &text));
    if (text != NULL) {
        CHECK_CONTAINS(text, "case_id: paths_case\n");
        CHECK_CONTAINS(text, "crop_error: crops path exists and is not a directory\n");
        free(text);
        text = NULL;
    }
    CHECK(join_test_path(path, sizeof(path), out_metrics_blocked, "metrics.csv"));
    CHECK(test_path_is_dir(path));
    (void)remove(path);
    (void)test_rmdir(path);
    CHECK(join_test_path(path2, sizeof(path2), out_metrics_blocked, "crops"));
    (void)remove(path2);
    CHECK(join_test_path(path2, sizeof(path2), out_metrics_blocked, "summary.txt"));
    (void)remove(path2);
    (void)test_rmdir(out_metrics_blocked);

    /* Valid output_dir with trailing slash is normalised and succeeds. */
    options.output_dir = out_trailing;
    isp_eval_error_clear(&err);
    status = isp_eval_report_write(&manifest, &result, &options, "v1", &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(join_test_path(path, sizeof(path), work, "out_trailing/summary.txt"));
    CHECK(test_path_exists(path));
    CHECK(join_test_path(path, sizeof(path), work, "out_trailing/crops/wall_off.ppm"));
    CHECK(check_crop_ppm(path, 2, 2, NULL));
    cleanup_report_dir(out_trailing_clean, rois_wall, 1);

    free(data_a);
    free(data_b);
    (void)remove(fixture_a);
    (void)remove(fixture_b);
    (void)test_rmdir(work);
}

int main(int argc, char **argv)
{
    const char *topic;

    if (argc < 2) {
        fprintf(stderr, "usage: %s <topic>\n", argv[0]);
        return 2;
    }
    topic = argv[1];
    if (strcmp(topic, "summary") == 0) {
        test_summary();
    } else if (strcmp(topic, "evidence") == 0) {
        test_evidence();
    } else if (strcmp(topic, "csv") == 0) {
        test_csv();
    } else if (strcmp(topic, "crops_nv12") == 0) {
        test_crops_nv12();
    } else if (strcmp(topic, "crops_ppm") == 0) {
        test_crops_ppm();
    } else if (strcmp(topic, "crop_errors") == 0) {
        test_crop_errors();
    } else if (strcmp(topic, "paths") == 0) {
        test_paths();
    } else {
        fprintf(stderr, "unknown topic: %s\n", topic);
        return 2;
    }
    if (g_failures != 0) {
        fprintf(stderr, "report test %s: %d of %d checks failed\n", topic, g_failures, g_checks);
        return 1;
    }
    printf("report test %s: %d checks passed\n", topic, g_checks);
    return 0;
}
