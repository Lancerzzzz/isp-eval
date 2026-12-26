/*
 * Unit tests for the v0.6 offline HTML visual report presentation layer
 * (src/html_report) and its public contract include/isp_eval/html_report.h.
 *
 * These tests build report models in memory and never require the parser or
 * image-embedding streams; they verify rendering, escaping, image embedding
 * whitelist/limits, output-file safety and model helpers.
 */
#include "isp_eval/html_report.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifndef ISP_EVAL_HTML_REPORT_TEST_BINDIR
#define ISP_EVAL_HTML_REPORT_TEST_BINDIR "."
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
        ++g_checks;                                                                                  \
        if ((actual) == NULL || (expected) == NULL || strcmp((actual), (expected)) != 0) {           \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: expected [%s] got [%s]\n", __FILE__, __LINE__,              \
                    (expected) != NULL ? (expected) : "(null)",                                      \
                    (actual) != NULL ? (actual) : "(null)");                                         \
        }                                                                                            \
    } while (0)

static bool contains_text(const char *haystack, const char *needle)
{
    return haystack != NULL && needle != NULL && strstr(haystack, needle) != NULL;
}

#define CHECK_CONTAINS(haystack, needle)                                                             \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (!contains_text((haystack), (needle))) {                                                  \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: missing [%s]\n", __FILE__, __LINE__, (needle));             \
        }                                                                                            \
    } while (0)

#define CHECK_NOT_CONTAINS(haystack, needle)                                                         \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (contains_text((haystack), (needle))) {                                                   \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: unexpected [%s]\n", __FILE__, __LINE__, (needle));          \
        }                                                                                            \
    } while (0)

static size_t count_occurrences(const char *haystack, const char *needle)
{
    size_t count = 0;
    size_t needle_len;
    const char *cursor;

    if (haystack == NULL || needle == NULL || needle[0] == '\0') {
        return 0;
    }
    needle_len = strlen(needle);
    cursor = haystack;
    while ((cursor = strstr(cursor, needle)) != NULL) {
        ++count;
        cursor += needle_len;
    }
    return count;
}

static bool contains_byte(const char *data, size_t len, unsigned char byte)
{
    return data != NULL && len > 0u && memchr(data, (int)byte, len) != NULL;
}

static void set_text(char *dst, size_t cap, const char *src)
{
    if (!isp_eval_html_copy_text(dst, cap, src)) {
        fprintf(stderr, "test setup error: text too long for buffer (%lu)\n", (unsigned long)cap);
        exit(2);
    }
}

static char *make_string(const char *prefix, const char *payload)
{
    size_t prefix_len = strlen(prefix);
    size_t payload_len = strlen(payload);
    char *out = (char *)malloc(prefix_len + payload_len + 1u);

    if (out == NULL) {
        fprintf(stderr, "test setup error: out of memory\n");
        exit(2);
    }
    memcpy(out, prefix, prefix_len);
    memcpy(out + prefix_len, payload, payload_len + 1u);
    return out;
}

static char *make_huge_uri(const char *prefix, size_t total_len)
{
    size_t prefix_len = strlen(prefix);
    char *out;
    size_t i;

    if (total_len <= prefix_len || total_len > (size_t)ISP_EVAL_HTML_MAX_IMAGE_DATA_URI_BYTES + 4096u) {
        fprintf(stderr, "test setup error: invalid huge uri length\n");
        exit(2);
    }
    out = (char *)malloc(total_len + 1u);
    if (out == NULL) {
        fprintf(stderr, "test setup error: out of memory for huge uri\n");
        exit(2);
    }
    memcpy(out, prefix, prefix_len);
    for (i = prefix_len; i < total_len; ++i) {
        out[i] = 'A';
    }
    out[total_len] = '\0';
    return out;
}

static void set_image_uri(isp_eval_html_image *image, const char *prefix, const char *payload, uint32_t width,
                          uint32_t height)
{
    image->present = true;
    set_text(image->mime, sizeof(image->mime), "image/png");
    image->width = width;
    image->height = height;
    image->data_uri = make_string(prefix, payload);
    image->error[0] = '\0';
}

static void set_image_missing(isp_eval_html_image *image, const char *reason)
{
    image->present = false;
    image->data_uri = NULL;
    image->width = 0;
    image->height = 0;
    if (reason != NULL) {
        set_text(image->error, sizeof(image->error), reason);
    }
}

static void set_crop_refs(isp_eval_html_crop_entry *entry, const char *roi)
{
    int written;

    set_text(entry->roi, sizeof(entry->roi), roi);
    written = snprintf(entry->off_ref, sizeof(entry->off_ref), "crops/%s_off.ppm", roi);
    if (written < 0 || (size_t)written >= sizeof(entry->off_ref)) {
        exit(2);
    }
    written = snprintf(entry->on_ref, sizeof(entry->on_ref), "crops/%s_on.ppm", roi);
    if (written < 0 || (size_t)written >= sizeof(entry->on_ref)) {
        exit(2);
    }
    written = snprintf(entry->ab_ref, sizeof(entry->ab_ref), "crops/%s_ab.ppm", roi);
    if (written < 0 || (size_t)written >= sizeof(entry->ab_ref)) {
        exit(2);
    }
    written = snprintf(entry->diff_ref, sizeof(entry->diff_ref), "crops/%s_diff.ppm", roi);
    if (written < 0 || (size_t)written >= sizeof(entry->diff_ref)) {
        exit(2);
    }
}

static void test_path(char *buf, size_t cap, const char *name)
{
    int written = snprintf(buf, cap, "%s/%s", ISP_EVAL_HTML_REPORT_TEST_BINDIR, name);

    if (written < 0 || (size_t)written >= cap) {
        fprintf(stderr, "test setup error: path too long\n");
        exit(2);
    }
}

static char *read_file_alloc(const char *path, size_t *out_len)
{
    FILE *fp = fopen(path, "rb");
    long size;
    char *buf;
    size_t got;

    if (fp == NULL) {
        return NULL;
    }
    if (fseek(fp, 0L, SEEK_END) != 0) {
        fclose(fp);
        return NULL;
    }
    size = ftell(fp);
    if (size < 0 || fseek(fp, 0L, SEEK_SET) != 0) {
        fclose(fp);
        return NULL;
    }
    buf = (char *)malloc((size_t)size + 1u);
    if (buf == NULL) {
        fclose(fp);
        return NULL;
    }
    got = fread(buf, 1u, (size_t)size, fp);
    fclose(fp);
    if (got != (size_t)size) {
        free(buf);
        return NULL;
    }
    buf[got] = '\0';
    if (out_len != NULL) {
        *out_len = got;
    }
    return buf;
}

static isp_eval_html_metric *add_metric(isp_eval_html_report *report, const char *id, const char *label,
                                        const char *role, const char *direction, const char *unit, bool valid,
                                        const char *a, const char *b, const char *delta, const char *reason)
{
    isp_eval_html_metric *metric = isp_eval_html_report_add_metric(report);

    if (metric == NULL) {
        fprintf(stderr, "test setup error: cannot add metric\n");
        exit(2);
    }
    set_text(metric->id, sizeof(metric->id), id);
    set_text(metric->label, sizeof(metric->label), label);
    set_text(metric->role, sizeof(metric->role), role);
    set_text(metric->direction, sizeof(metric->direction), direction);
    set_text(metric->unit, sizeof(metric->unit), unit);
    metric->valid = valid;
    set_text(metric->a_value, sizeof(metric->a_value), a);
    set_text(metric->b_value, sizeof(metric->b_value), b);
    set_text(metric->delta, sizeof(metric->delta), delta);
    set_text(metric->invalid_reason, sizeof(metric->invalid_reason), reason);
    return metric;
}

static void build_image_report(isp_eval_html_report *report)
{
    isp_eval_html_crop_entry *crop;
    isp_eval_html_crop_error *crop_error;

    isp_eval_html_report_init(report);
    report->kind = ISP_EVAL_HTML_KIND_IMAGE_RUN;
    set_text(report->case_id, sizeof(report->case_id), "synthetic_color_transform");
    set_text(report->module, sizeof(report->module), "color_transform");
    set_text(report->scene, sizeof(report->scene), "color_bars_wrong_matrix_swapped_to_target");
    set_text(report->provenance, sizeof(report->provenance), "synthetic_selfcheck");
    set_text(report->data_note, sizeof(report->data_note),
             "synthetic self-check only; does not validate a real ISP or real-device image quality");
    set_text(report->source_id, sizeof(report->source_id), "isp-eval-synth-render/0.4.0/synthetic_color_transform");
    set_text(report->source_frames, sizeof(report->source_frames), "frame 0 (single)");
    set_text(report->exposure_group, sizeof(report->exposure_group), "single");
    set_text(report->arm_a_config, sizeof(report->arm_a_config), "synthetic:color_transform=off;bars");
    set_text(report->arm_b_config, sizeof(report->arm_b_config), "synthetic:color_transform=on;target");
    set_text(report->switch_confirmed, sizeof(report->switch_confirmed), "yes");
    set_text(report->evaluator_version, sizeof(report->evaluator_version), "isp-eval 0.5.0+git.a727986f4ebb");
    set_text(report->contract_version, sizeof(report->contract_version), "1");
    set_text(report->verdict, sizeof(report->verdict), "improved");
    set_text(report->verdict_reason, sizeof(report->verdict_reason), "target_improved");
    set_text(report->side_effect, sizeof(report->side_effect), "clean");
    set_text(report->side_effect_note, sizeof(report->side_effect_note),
             "range_guard_measured: gray_error=0.000; all within thresholds");
    set_text(report->crop_frame_offset, sizeof(report->crop_frame_offset), "0");

    (void)add_metric(report, "target_rgb_error", "Primary color_bars RGB MAE vs RGB8 target", "target",
                     "lower_is_better", "code8", true, "51.2083", "0", "-51.2083", "");
    (void)add_metric(report, "uv_order_margin", "Chromatic pixels U/V-swap MAE margin", "side_effect",
                     "higher_is_better", "code8", true, "-33.3333", "49.6667", "83", "");
    (void)add_metric(report, "guard_gray_error", "Guard range_guard RGB MAE vs target", "side_effect",
                     "lower_is_better", "code8", true, "0", "0", "0", "");
    (void)add_metric(report, "guard_black_clip_pct", "Guard range_guard unintended black clipping", "side_effect",
                     "lower_is_better", "% pixels", false, "", "", "", "missing_roi:range_guard");

    crop = isp_eval_html_report_add_crop(report, "color_bars");
    if (crop == NULL) {
        exit(2);
    }
    set_crop_refs(crop, "color_bars");
    crop = isp_eval_html_report_add_crop(report, "range_guard");
    if (crop == NULL) {
        exit(2);
    }
    set_crop_refs(crop, "range_guard");
    crop = isp_eval_html_report_add_crop(report, "missing_roi");
    if (crop == NULL) {
        exit(2);
    }
    set_crop_refs(crop, "missing_roi");

    crop_error = isp_eval_html_report_add_crop_error(report);
    if (crop_error == NULL) {
        exit(2);
    }
    set_text(crop_error->reason, sizeof(crop_error->reason), "ab_mismatch: matrix bt709 != bt601");
    crop_error = isp_eval_html_report_add_crop_error(report);
    if (crop_error == NULL) {
        exit(2);
    }
    set_text(crop_error->roi, sizeof(crop_error->roi), "range_guard");
    set_text(crop_error->reason, sizeof(crop_error->reason), "invalid_roi: roi out of bounds");
}

static void build_image_images(isp_eval_html_images *images)
{
    isp_eval_html_roi_images *roi;

    isp_eval_html_images_init(images);
    roi = isp_eval_html_images_add_roi(images, "color_bars");
    if (roi == NULL) {
        exit(2);
    }
    set_image_uri(&roi->off, "data:image/png;base64,", "AAA1", 48u, 48u);
    set_image_uri(&roi->on, "data:image/png;base64,", "AAA2", 48u, 48u);
    set_image_uri(&roi->ab, "data:image/png;base64,", "AAA3", 100u, 48u);
    set_image_uri(&roi->diff, "data:image/png;base64,", "AAA4", 48u, 48u);

    roi = isp_eval_html_images_add_roi(images, "range_guard");
    if (roi == NULL) {
        exit(2);
    }
    set_image_uri(&roi->off, "data:image/bmp;base64,", "AAA5", 24u, 48u);
    set_image_uri(&roi->on, "data:image/bmp;base64,", "AAA6", 24u, 48u);
    set_image_uri(&roi->ab, "data:image/bmp;base64,", "AAA7", 52u, 48u);
    set_image_missing(&roi->diff, "缺少差异图文件");
}

static void build_trace_report(isp_eval_html_report *report)
{
    isp_eval_html_reference *ref;

    isp_eval_html_report_init(report);
    report->kind = ISP_EVAL_HTML_KIND_TRACE;
    set_text(report->case_id, sizeof(report->case_id), "example_ae_control");
    set_text(report->module, sizeof(report->module), "ae_control");
    set_text(report->scene, sizeof(report->scene), "light_step_target_luma");
    set_text(report->provenance, sizeof(report->provenance), "synthetic_selfcheck");
    set_text(report->data_note, sizeof(report->data_note),
             "synthetic self-check only; does not validate a real ISP or real-device image quality, and is not "
             "hardware acceptance or a real device record");
    set_text(report->trace_schema, sizeof(report->trace_schema), "1");
    set_text(report->trace_source, sizeof(report->trace_source), "synthetic_trace_example/logs");
    set_text(report->device, sizeof(report->device), "example-device-fw-0.0");
    set_text(report->time_basis, sizeof(report->time_basis), "relative_ms");
    set_text(report->sync_tolerance_ms, sizeof(report->sync_tolerance_ms), "100");
    set_text(report->frame_count, sizeof(report->frame_count), "16");
    set_text(report->event_count, sizeof(report->event_count), "2");
    set_text(report->reference_count_text, sizeof(report->reference_count_text), "2");
    set_text(report->log_format, sizeof(report->log_format), "valid");
    set_text(report->log_format_reason, sizeof(report->log_format_reason), "all_format_checks_passed");
    set_text(report->controlled_ab, sizeof(report->controlled_ab), "improved");
    set_text(report->controlled_ab_reason, sizeof(report->controlled_ab_reason),
             "target_improved:ae_settle_time_ms=120.000->40.000;ae_luma_error=11.833->6.667");
    set_text(report->hardware_evidence, sizeof(report->hardware_evidence), "unverified");
    set_text(report->hardware_evidence_reason, sizeof(report->hardware_evidence_reason),
             "synthetic_selfcheck_hardware_evidence_unverified");
    set_text(report->side_effect, sizeof(report->side_effect), "clean");
    set_text(report->side_effect_note, sizeof(report->side_effect_note),
             "guard_clean:ae_oscillation_count=0->0:delta=0");
    set_text(report->missing_fields, sizeof(report->missing_fields),
             "ae_control_luma;af_motor_position_steps");
    set_text(report->frame_reference_missing, sizeof(report->frame_reference_missing), "target_luma");

    (void)add_metric(report, "ae_settle_time_ms", "AE perturbation settle time", "target", "lower_is_better", "ms",
                     true, "120", "40", "-80", "");
    (void)add_metric(report, "ae_luma_error", "AE independent observed luma error vs target", "target",
                     "lower_is_better", "code8", true, "11.8333", "6.66667", "-5.16667", "");
    (void)add_metric(report, "ae_oscillation_count", "AE post-perturbation oscillation count", "side_effect",
                     "lower_is_better", "count", true, "0", "0", "0", "");
    (void)add_metric(report, "af_focus_time_ms", "AF focus time", "target", "lower_is_better", "ms", false, "", "",
                     "", "missing_fields:af_motor_position_steps");

    ref = isp_eval_html_report_add_reference(report);
    if (ref == NULL) {
        exit(2);
    }
    set_text(ref->name, sizeof(ref->name), "target_luma");
    set_text(ref->kind, sizeof(ref->kind), "target_luma");
    set_text(ref->present, sizeof(ref->present), "yes");
    set_text(ref->valid, sizeof(ref->valid), "yes");
    set_text(ref->independent, sizeof(ref->independent), "yes");
    set_text(ref->source, sizeof(ref->source), "synthetic_reference/ae_control/target_luma");
    ref->has_value = true;
    set_text(ref->value, sizeof(ref->value), "128");
    set_text(ref->unit, sizeof(ref->unit), "code8");
    ref->has_time_ms = true;
    set_text(ref->time_ms, sizeof(ref->time_ms), "1000");
    set_text(ref->missing_reason, sizeof(ref->missing_reason), "-");

    ref = isp_eval_html_report_add_reference(report);
    if (ref == NULL) {
        exit(2);
    }
    set_text(ref->name, sizeof(ref->name), "target_color");
    set_text(ref->kind, sizeof(ref->kind), "target_color");
    set_text(ref->present, sizeof(ref->present), "no");
    set_text(ref->valid, sizeof(ref->valid), "no");
    set_text(ref->independent, sizeof(ref->independent), "no");
    set_text(ref->source, sizeof(ref->source), "synthetic_reference/ae_control/target_color");
    ref->has_value = false;
    ref->has_time_ms = false;
    set_text(ref->unit, sizeof(ref->unit), "");
    set_text(ref->missing_reason, sizeof(ref->missing_reason), "reference_not_provided");
}

/* ------------------------------------------------------------------------- */
/* Topic: image                                                              */
/* ------------------------------------------------------------------------- */

static void test_image(void)
{
    isp_eval_html_report report;
    isp_eval_html_images images;
    isp_eval_error err;
    char *html = NULL;
    size_t len = 0;
    size_t header_pos;
    size_t explain_pos;
    size_t header_end;

    build_image_report(&report);
    build_image_images(&images);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_render(&report, &images, &html, &len, &err) == ISP_EVAL_OK);
    CHECK(html != NULL);
    CHECK(len > 0u && strlen(html) == len);
    if (html == NULL) {
        return;
    }

    /* First screen: case, module, result, synthetic badge, one-sentence data explanation. */
    CHECK_CONTAINS(html, "<!DOCTYPE html>");
    CHECK_CONTAINS(html, "<html lang=\"zh-CN\">");
    CHECK_CONTAINS(html, "synthetic_color_transform");
    CHECK_CONTAINS(html, "color_transform");
    CHECK_CONTAINS(html, "color_bars_wrong_matrix_swapped_to_target");
    CHECK_CONTAINS(html, "改善（improved）");
    CHECK_CONTAINS(html, "合成自检");
    CHECK_CONTAINS(html, "synthetic_selfcheck");
    CHECK_CONTAINS(html, "合成自检 · 非真机/非硬件验收");
    CHECK_CONTAINS(html, "synthetic self-check only; does not validate a real ISP");
    CHECK_CONTAINS(html, "一句话解读");
    CHECK_CONTAINS(html, "target_rgb_error");
    CHECK_CONTAINS(html, "51.2083");
    CHECK_CONTAINS(html, "从 <b>51.2083</b> 变为 <b>0</b> code8");
    CHECK_CONTAINS(html, "差量 <b>-51.2083</b>");
    CHECK_CONTAINS(html, "越低越好");
    CHECK_CONTAINS(html, "lower_is_better");
    CHECK_CONTAINS(html, "无代价（已测）");
    header_pos = (size_t)(strstr(html, "<header class=\"hero\">") - html);
    explain_pos = (size_t)(strstr(html, "一句话解读") - html);
    header_end = (size_t)(strstr(html, "</header>") - html);
    CHECK(strstr(html, "<header class=\"hero\">") != NULL);
    CHECK(strstr(html, "一句话解读") != NULL);
    CHECK(strstr(html, "</header>") != NULL);
    CHECK(header_pos < explain_pos && explain_pos < header_end);

    /* Main benefit/cost summary from real fields only. */
    CHECK_CONTAINS(html, "主收益与代价摘要");
    CHECK_CONTAINS(html, "目标指标（主收益 / 目标变化）");
    CHECK_CONTAINS(html, "副作用指标与代价");
    CHECK_CONTAINS(html, "range_guard_measured: gray_error=0.000; all within thresholds");
    CHECK_CONTAINS(html, "uv_order_margin");
    CHECK_CONTAINS(html, "83");
    CHECK_CONTAINS(html, "越高越好");
    CHECK_CONTAINS(html, "guard_gray_error");
    CHECK_CONTAINS(html, "上方列出报告中有非零差量或无效的副作用指标（其余 1 项差量为 0");
    CHECK_CONTAINS(html, "不跨单位评分");
    CHECK_CONTAINS(html, "不补造阈值");
    CHECK_NOT_CONTAINS(html, "通过");

    /* Full metrics table is collapsible and shows invalid metric reason, never zero. */
    CHECK_CONTAINS(html, "<details class=\"fold\" open><summary>完整指标表（4 项，可折叠）</summary>");
    CHECK_CONTAINS(html, "<code>guard_black_clip_pct</code>");
    CHECK_CONTAINS(html, "无效：missing_roi:range_guard");
    CHECK_CONTAINS(html, "报告未提供有效数值，不按 0 处理");
    CHECK_CONTAINS(html, "<td class=\"num\">—</td>");

    /* Crops: same-ROI OFF/ON/AB/diff, dimensions, original-size CSS toggle, diff scale note. */
    CHECK_CONTAINS(html, "局部图像对照（同一 ROI）");
    CHECK_CONTAINS(html, "比例说明");
    CHECK_CONTAINS(html, "并排图宽度 = 2×ROI 宽度 + 4 像素灰条");
    CHECK_CONTAINS(html, "绝对差异图 |OFF−ON|");
    CHECK_CONTAINS(html, "0–255，不放大、不缩放");
    CHECK_CONTAINS(html, "不代表改善方向");
    CHECK_CONTAINS(html, "data:image/png;base64,AAA1");
    CHECK_CONTAINS(html, "data:image/png;base64,AAA2");
    CHECK_CONTAINS(html, "data:image/png;base64,AAA3");
    CHECK_CONTAINS(html, "data:image/png;base64,AAA4");
    CHECK_CONTAINS(html, "data:image/bmp;base64,AAA5");
    CHECK_CONTAINS(html, "data:image/bmp;base64,AAA6");
    CHECK_CONTAINS(html, "data:image/bmp;base64,AAA7");
    CHECK_CONTAINS(html, "48×48 像素");
    CHECK_CONTAINS(html, "100×48 像素");
    CHECK_CONTAINS(html, "24×48 像素");
    CHECK_CONTAINS(html, "52×48 像素");
    CHECK(count_occurrences(html, "<img ") == 7u);
    CHECK(count_occurrences(html, "class=\"orig-toggle\"") == 7u);
    CHECK(count_occurrences(html, ">查看原尺寸</label>") == 7u);
    CHECK_CONTAINS(html, "id=\"orig-0-0\"");
    CHECK_CONTAINS(html, "for=\"orig-0-3\"");
    CHECK_CONTAINS(html, "该图不可用：缺少差异图文件");
    CHECK(count_occurrences(html, "该图不可用") == 5u);
    CHECK_CONTAINS(html, "未提供嵌入图像");

    /* Crop errors are shown in crops and missing-evidence sections. */
    CHECK_CONTAINS(html, "局部图错误");
    CHECK_CONTAINS(html, "ab_mismatch: matrix bt709 != bt601");
    CHECK_CONTAINS(html, "invalid_roi: roi out of bounds");
    CHECK_CONTAINS(html, "ROI <code>range_guard</code>：");

    /* Missing evidence section and raw fields. */
    CHECK_CONTAINS(html, "缺失证据与边界");
    CHECK_CONTAINS(html, "指标 <code>guard_black_clip_pct</code> 无效：missing_roi:range_guard");
    CHECK_CONTAINS(html, "ROI <code>missing_roi</code> 的 OFF（A 臂） 图像不可用：未提供嵌入图像");
    CHECK_CONTAINS(html, "报告原始字段");
    CHECK_CONTAINS(html, "isp-eval 0.5.0+git.a727986f4ebb");
    CHECK_CONTAINS(html, "<th>crop_frame_offset</th>");

    isp_eval_html_free(html);
    isp_eval_html_images_free(&images);
    isp_eval_html_report_free(&report);
}

/* ------------------------------------------------------------------------- */
/* Topic: trace                                                              */
/* ------------------------------------------------------------------------- */

static void test_trace(void)
{
    isp_eval_html_report report;
    isp_eval_error err;
    char *html = NULL;
    size_t len = 0;

    build_trace_report(&report);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_render(&report, NULL, &html, &len, &err) == ISP_EVAL_OK);
    CHECK(html != NULL);
    CHECK(len > 0u);
    if (html == NULL) {
        return;
    }

    CHECK_CONTAINS(html, "example_ae_control");
    CHECK_CONTAINS(html, "ae_control");
    CHECK_CONTAINS(html, "light_step_target_luma");
    CHECK_CONTAINS(html, "日志 trace");
    CHECK_CONTAINS(html, "合成自检 · 非真机/非硬件验收");
    CHECK_CONTAINS(html, "一句话解读");
    CHECK_CONTAINS(html, "受控 A/B 为“改善（improved）”");
    CHECK_CONTAINS(html, "target_improved:ae_settle_time_ms=120.000-&gt;40.000;ae_luma_error=11.833-&gt;6.667");
    CHECK_CONTAINS(html, "日志格式有效（valid）");
    CHECK_CONTAINS(html, "硬件证据未验证（unverified）");
    CHECK_CONTAINS(html, "synthetic_selfcheck_hardware_evidence_unverified");
    CHECK_CONTAINS(html, "代价无代价（已测）");
    CHECK_CONTAINS(html, "从 <b>120</b> 变为 <b>40</b> ms");
    CHECK_CONTAINS(html, "差量 <b>-80</b>");
    CHECK_CONTAINS(html, "来源为合成自检（非真机）");
    CHECK_NOT_CONTAINS(html, "通过");

    /* Three axes and cost are shown separately with their own reasons. */
    CHECK_CONTAINS(html, "三轴结论与代价（分列）");
    CHECK_CONTAINS(html, "日志格式 log_format");
    CHECK_CONTAINS(html, "受控 A/B controlled_ab");
    CHECK_CONTAINS(html, "硬件证据 hardware_evidence（仅本地日志字段一致性）");
    CHECK_CONTAINS(html, "代价/副作用 side_effect（独立）");
    CHECK_CONTAINS(html, "all_format_checks_passed");
    CHECK_CONTAINS(html, "guard_clean:ae_oscillation_count=0-&gt;0:delta=0");
    CHECK_CONTAINS(html, "硬件证据未验证（unverified）：synthetic_selfcheck_hardware_evidence_unverified");

    /* Missing evidence includes missing fields, frame reference, reference state and invalid metric. */
    CHECK_CONTAINS(html, "缺失证据与边界");
    CHECK_CONTAINS(html, "缺失字段 missing_fields：ae_control_luma;af_motor_position_steps");
    CHECK_CONTAINS(html, "帧级参考缺失 frame_reference_missing：target_luma");
    CHECK_CONTAINS(html, "参考 <code>target_color</code>：present=<code>no</code>");
    CHECK_CONTAINS(html, "missing_reason=<code>reference_not_provided</code>");
    CHECK_CONTAINS(html, "指标 <code>af_focus_time_ms</code> 无效：missing_fields:af_motor_position_steps");

    /* References table and report fields. */
    CHECK_CONTAINS(html, "参考声明 references（2 项）");
    CHECK_CONTAINS(html, "synthetic_reference/ae_control/target_luma");
    CHECK_CONTAINS(html, "<td class=\"num\">128</td>");
    CHECK_CONTAINS(html, "<td class=\"num\">1000</td>");
    CHECK_CONTAINS(html, "synthetic_reference/ae_control/target_color");
    CHECK_CONTAINS(html, "报告原始字段");
    CHECK_CONTAINS(html, "<th>device</th>");
    CHECK_CONTAINS(html, "example-device-fw-0.0");
    CHECK_CONTAINS(html, "<th>time_basis</th>");
    CHECK_CONTAINS(html, "relative_ms");
    CHECK_CONTAINS(html, "<th>sync_tolerance_ms</th>");
    CHECK_CONTAINS(html, "missing_fields");
    CHECK_CONTAINS(html, "frame_reference_missing");

    /* Trace reports carry no crops and must never fabricate images. */
    CHECK_NOT_CONTAINS(html, "<img ");
    CHECK_NOT_CONTAINS(html, "局部图像对照");
    CHECK_CONTAINS(html, "日志 trace 报告不包含 crops/ 局部图");
    CHECK_CONTAINS(html, "完整指标表（4 项，可折叠）");
    CHECK_CONTAINS(html, "ae_settle_time_ms");
    CHECK_CONTAINS(html, "af_focus_time_ms");

    isp_eval_html_free(html);
    isp_eval_html_report_free(&report);
}

/* ------------------------------------------------------------------------- */
/* Topic: escape                                                             */
/* ------------------------------------------------------------------------- */

static void test_escape(void)
{
    isp_eval_html_report report;
    char *html = NULL;
    size_t len = 0;
    isp_eval_error err;
    const char *payload_tag = "<script>alert('x')</script>";
    const char *payload_attr = "\" onmouseover=\"alert(1)";
    const char *payload_style = "</style><img src=x onerror=alert(2)>";

    build_image_report(&report);
    set_text(report.case_id, sizeof(report.case_id), payload_tag);
    set_text(report.module, sizeof(report.module), "\"'&<>");
    set_text(report.scene, sizeof(report.scene), payload_style);
    set_text(report.provenance, sizeof(report.provenance), "javascript:alert(3)");
    set_text(report.data_note, sizeof(report.data_note), "<b onmouseover=\"alert(4)\">x</b>");
    set_text(report.verdict, sizeof(report.verdict), payload_attr);
    set_text(report.verdict_reason, sizeof(report.verdict_reason), "& < > \" '");
    set_text(report.side_effect, sizeof(report.side_effect), payload_attr);
    set_text(report.side_effect_note, sizeof(report.side_effect_note), payload_tag);
    set_text(report.crop_errors[0].roi, sizeof(report.crop_errors[0].roi), "<b>roi</b>");
    set_text(report.crop_errors[0].reason, sizeof(report.crop_errors[0].reason), payload_style);
    set_text(report.crops[0].roi, sizeof(report.crops[0].roi), "<svg/onload=alert(7)>");
    set_text(report.metrics[0].id, sizeof(report.metrics[0].id), "<i id=x>");
    set_text(report.metrics[0].label, sizeof(report.metrics[0].label), payload_tag);
    set_text(report.metrics[0].role, sizeof(report.metrics[0].role), "<r>");
    set_text(report.metrics[0].direction, sizeof(report.metrics[0].direction), "<d>");
    set_text(report.metrics[0].unit, sizeof(report.metrics[0].unit), "<u>");
    set_text(report.metrics[0].a_value, sizeof(report.metrics[0].a_value), "<a>");
    set_text(report.metrics[0].b_value, sizeof(report.metrics[0].b_value), "<b>");
    set_text(report.metrics[0].delta, sizeof(report.metrics[0].delta), "<delta>");
    set_text(report.metrics[3].invalid_reason, sizeof(report.metrics[3].invalid_reason),
             "<img src=x onerror=alert(6)>");

    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_render(&report, NULL, &html, &len, &err) == ISP_EVAL_OK);
    CHECK(html != NULL);
    if (html != NULL) {
        CHECK_NOT_CONTAINS(html, "<script");
        CHECK_NOT_CONTAINS(html, "</script");
        CHECK_NOT_CONTAINS(html, "</style><img");
        CHECK_NOT_CONTAINS(html, "onmouseover=\"alert");
        CHECK_NOT_CONTAINS(html, "<svg");
        CHECK_NOT_CONTAINS(html, "<img src=x");
        CHECK_NOT_CONTAINS(html, "<i id=x>");
        CHECK_CONTAINS(html, "&lt;script&gt;alert(&#39;x&#39;)&lt;/script&gt;");
        CHECK_CONTAINS(html, "&quot; onmouseover=&quot;alert(1)");
        CHECK_CONTAINS(html, "&lt;/style&gt;&lt;img src=x onerror=alert(2)&gt;");
        CHECK_CONTAINS(html, "&amp; &lt; &gt; &quot; &#39;");
        CHECK_CONTAINS(html, "来源声明未验证");
        CHECK_CONTAINS(html, "javascript:alert(3)");
        isp_eval_html_free(html);
        html = NULL;
    }
    isp_eval_html_report_free(&report);

    /* Trace reference/missing-field fields are escaped too. */
    build_trace_report(&report);
    set_text(report.references[0].name, sizeof(report.references[0].name), payload_tag);
    set_text(report.references[0].source, sizeof(report.references[0].source), "</td><script>s()</script>");
    set_text(report.missing_fields, sizeof(report.missing_fields), payload_tag);
    set_text(report.frame_reference_missing, sizeof(report.frame_reference_missing), payload_attr);
    set_text(report.log_format, sizeof(report.log_format), "invalid");
    set_text(report.log_format_reason, sizeof(report.log_format_reason), payload_style);
    set_text(report.controlled_ab_reason, sizeof(report.controlled_ab_reason), payload_tag);
    set_text(report.hardware_evidence, sizeof(report.hardware_evidence), "contradicted");
    set_text(report.hardware_evidence_reason, sizeof(report.hardware_evidence_reason), payload_style);
    set_text(report.references[1].name, sizeof(report.references[1].name), "'><b>ref</b>");
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_render(&report, NULL, &html, &len, &err) == ISP_EVAL_OK);
    CHECK(html != NULL);
    if (html != NULL) {
        CHECK_NOT_CONTAINS(html, "<script");
        CHECK_NOT_CONTAINS(html, "</td><script");
        CHECK_NOT_CONTAINS(html, "<b>ref</b>");
        CHECK_CONTAINS(html, "&lt;script&gt;alert(&#39;x&#39;)&lt;/script&gt;");
        CHECK_CONTAINS(html, "&lt;/td&gt;&lt;script&gt;s()&lt;/script&gt;");
        CHECK_CONTAINS(html, "&#39;&gt;&lt;b&gt;ref&lt;/b&gt;");
        CHECK_CONTAINS(html, "存在矛盾（contradicted）");
        isp_eval_html_free(html);
        html = NULL;
    }
    isp_eval_html_report_free(&report);

    /* Control bytes and invalid UTF-8 are sanitized; valid UTF-8 (Chinese) is preserved. */
    {
        isp_eval_html_report minimal;
        char weird[32];
        size_t pos = 0;

        memset(&minimal, 0, sizeof(minimal));
        minimal.kind = ISP_EVAL_HTML_KIND_IMAGE_RUN;
        weird[pos++] = 'A';
        weird[pos++] = (char)0x01;
        weird[pos++] = (char)0x7F;
        weird[pos++] = 'B';
        weird[pos++] = (char)0xE6;
        weird[pos++] = (char)0x94;
        weird[pos++] = (char)0xB9;
        weird[pos++] = (char)0xE5;
        weird[pos++] = (char)0x96;
        weird[pos++] = (char)0x84;
        weird[pos++] = (char)0xFF;
        weird[pos++] = 'C';
        weird[pos] = '\0';
        memcpy(minimal.case_id, weird, pos + 1u);
        set_text(minimal.module, sizeof(minimal.module), "gamma");
        set_text(minimal.scene, sizeof(minimal.scene), "scene");
        set_text(minimal.provenance, sizeof(minimal.provenance), "real_device");
        set_text(minimal.verdict, sizeof(minimal.verdict), "no_significant_change");
        set_text(minimal.side_effect, sizeof(minimal.side_effect), "unmeasured");
        isp_eval_error_clear(&err);
        CHECK(isp_eval_html_render(&minimal, NULL, &html, &len, &err) == ISP_EVAL_OK);
        CHECK(html != NULL);
        if (html != NULL) {
            CHECK(!contains_byte(html, len, 0x01u));
            CHECK(!contains_byte(html, len, 0x7Fu));
            CHECK(!contains_byte(html, len, 0xFFu));
            CHECK_CONTAINS(html, "\xE6\x94\xB9\xE5\x96\x84");
            CHECK_CONTAINS(html, "\xEF\xBF\xBD");
            isp_eval_html_free(html);
            html = NULL;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Topic: assets (image data URI whitelist and resource limits)              */
/* ------------------------------------------------------------------------- */

static void init_min_image_report(isp_eval_html_report *report, const char *provenance)
{
    isp_eval_html_report_init(report);
    report->kind = ISP_EVAL_HTML_KIND_IMAGE_RUN;
    set_text(report->case_id, sizeof(report->case_id), "minimal_case");
    set_text(report->module, sizeof(report->module), "gamma");
    set_text(report->scene, sizeof(report->scene), "scene");
    set_text(report->provenance, sizeof(report->provenance), provenance);
    set_text(report->data_note, sizeof(report->data_note), "note");
    set_text(report->switch_confirmed, sizeof(report->switch_confirmed), "yes");
    set_text(report->evaluator_version, sizeof(report->evaluator_version), "isp-eval 0.5.0");
    set_text(report->contract_version, sizeof(report->contract_version), "1");
    set_text(report->verdict, sizeof(report->verdict), "improved");
    set_text(report->verdict_reason, sizeof(report->verdict_reason), "target_improved");
    set_text(report->side_effect, sizeof(report->side_effect), "clean");
    set_text(report->side_effect_note, sizeof(report->side_effect_note), "guard_clean");
    set_text(report->crop_frame_offset, sizeof(report->crop_frame_offset), "0");
    (void)add_metric(report, "m", "Metric", "target", "lower_is_better", "code8", true, "2", "1", "-1", "");
}

static void add_crop_and_roi(isp_eval_html_report *report, isp_eval_html_images *images, const char *roi)
{
    isp_eval_html_crop_entry *crop = isp_eval_html_report_add_crop(report, roi);
    isp_eval_html_roi_images *roi_images;

    if (crop == NULL) {
        fprintf(stderr, "test setup error: cannot add crop\n");
        exit(2);
    }
    set_crop_refs(crop, roi);
    roi_images = isp_eval_html_images_add_roi(images, roi);
    if (roi_images == NULL) {
        fprintf(stderr, "test setup error: cannot add roi images\n");
        exit(2);
    }
}

static void test_assets(void)
{
    isp_eval_error err;
    char *html = NULL;
    size_t len = 0;
    size_t i;

    {
        static const struct {
            const char *roi;
            const char *uri;
            const char *reason;
            uint32_t width;
            uint32_t height;
        } bad_uris[] = {
            {"bad_http", "http://evil.example/x.png", "不是允许的内嵌位图", 8u, 8u},
            {"bad_js", "javascript:alert(1)", "不是允许的内嵌位图", 8u, 8u},
            {"bad_svg", "data:image/svg+xml;base64,PHN2Zz4=", "不是允许的内嵌位图", 8u, 8u},
            {"bad_html", "data:text/html;base64,PHNjcmlwdD4=", "不是允许的内嵌位图", 8u, 8u},
            {"bad_b64", "data:image/png;base64,@@@@", "base64 数据无效", 8u, 8u},
            {"bad_pad", "data:image/png;base64,AA=A", "base64 数据无效", 8u, 8u},
            {"bad_empty_b64", "data:image/png;base64,", "不是允许的内嵌位图", 8u, 8u},
            {"bad_dims", "data:image/png;base64,AAAA", "图像尺寸信息无效", 0u, 8u},
            {"bad_dims2", "data:image/png;base64,AAAA", "图像尺寸超出资源限制", 16385u, 1u},
            {"bad_pixels", "data:image/png;base64,AAAA", "图像尺寸超出资源限制", 4096u, 2048u},
        };

        for (i = 0; i < sizeof(bad_uris) / sizeof(bad_uris[0]); ++i) {
            isp_eval_html_report report;
            isp_eval_html_images images;
            isp_eval_html_roi_images *roi;

            init_min_image_report(&report, "synthetic_selfcheck");
            isp_eval_html_images_init(&images);
            add_crop_and_roi(&report, &images, bad_uris[i].roi);
            roi = &images.rois[images.roi_count - 1u];
            set_image_uri(&roi->off, "", bad_uris[i].uri, bad_uris[i].width, bad_uris[i].height);
            isp_eval_error_clear(&err);
            CHECK(isp_eval_html_render(&report, &images, &html, &len, &err) == ISP_EVAL_OK);
            CHECK(html != NULL);
            if (html != NULL) {
                CHECK_NOT_CONTAINS(html, "<img ");
                CHECK_CONTAINS(html, "该图不可用：");
                CHECK_CONTAINS(html, bad_uris[i].reason);
                CHECK_NOT_CONTAINS(html, "http://evil.example/x.png");
                CHECK_NOT_CONTAINS(html, "javascript:alert(1)");
                CHECK_NOT_CONTAINS(html, "PHN2Zz4=");
                CHECK_NOT_CONTAINS(html, "PHNjcmlwdD4=");
                isp_eval_html_free(html);
                html = NULL;
            }
            isp_eval_html_images_free(&images);
            isp_eval_html_report_free(&report);
        }
    }

    /* Missing data URI, present=false with/without error. */
    {
        static const struct {
            bool present;
            const char *error;
            const char *expected;
        } missing_cases[] = {
            {true, "", "图像数据缺失"},
            {false, "缺少图像文件", "缺少图像文件"},
            {false, "", "图像不可用（未记录原因）"},
        };

        for (i = 0; i < sizeof(missing_cases) / sizeof(missing_cases[0]); ++i) {
            isp_eval_html_report report;
            isp_eval_html_images images;
            isp_eval_html_roi_images *roi;

            init_min_image_report(&report, "real_device");
            isp_eval_html_images_init(&images);
            add_crop_and_roi(&report, &images, "missing_roi");
            roi = &images.rois[images.roi_count - 1u];
            roi->off.present = missing_cases[i].present;
            roi->off.width = 8u;
            roi->off.height = 8u;
            roi->off.data_uri = NULL;
            set_text(roi->off.error, sizeof(roi->off.error), missing_cases[i].error);
            isp_eval_error_clear(&err);
            CHECK(isp_eval_html_render(&report, &images, &html, &len, &err) == ISP_EVAL_OK);
            CHECK(html != NULL);
            if (html != NULL) {
                CHECK_NOT_CONTAINS(html, "<img ");
                CHECK_CONTAINS(html, missing_cases[i].expected);
                isp_eval_html_free(html);
                html = NULL;
            }
            isp_eval_html_images_free(&images);
            isp_eval_html_report_free(&report);
        }
    }

    /* Valid PNG and BMP data URIs are embedded with dimensions and original-size control. */
    {
        isp_eval_html_report report;
        isp_eval_html_images images;
        isp_eval_html_roi_images *roi;

        init_min_image_report(&report, "synthetic_selfcheck");
        isp_eval_html_images_init(&images);
        add_crop_and_roi(&report, &images, "roi_png");
        roi = &images.rois[images.roi_count - 1u];
        set_image_uri(&roi->off, "data:image/png;base64,", "AAAA", 48u, 48u);
        add_crop_and_roi(&report, &images, "roi_bmp");
        roi = &images.rois[images.roi_count - 1u];
        set_image_uri(&roi->off, "data:image/bmp;base64,", "AAA1", 20u, 10u);
        isp_eval_error_clear(&err);
        CHECK(isp_eval_html_render(&report, &images, &html, &len, &err) == ISP_EVAL_OK);
        CHECK(html != NULL);
        if (html != NULL) {
            CHECK(count_occurrences(html, "<img ") == 2u);
            CHECK_CONTAINS(html, "src=\"data:image/png;base64,AAAA\"");
            CHECK_CONTAINS(html, "src=\"data:image/bmp;base64,AAA1\"");
            CHECK_CONTAINS(html, "48×48 像素");
            CHECK_CONTAINS(html, "20×10 像素");
            CHECK(count_occurrences(html, "该图不可用") == 6u);
            isp_eval_html_free(html);
            html = NULL;
        }
        isp_eval_html_images_free(&images);
        isp_eval_html_report_free(&report);
    }

    /* A single data URI over the per-image limit is treated as an unavailable placeholder, not fatal. */
    {
        isp_eval_html_report report;
        isp_eval_html_images images;
        isp_eval_html_roi_images *roi;

        init_min_image_report(&report, "synthetic_selfcheck");
        isp_eval_html_images_init(&images);
        add_crop_and_roi(&report, &images, "huge");
        roi = &images.rois[images.roi_count - 1u];
        roi->off.present = true;
        roi->off.width = 48u;
        roi->off.height = 48u;
        roi->off.data_uri = make_huge_uri("data:image/png;base64,",
                                         (size_t)ISP_EVAL_HTML_MAX_IMAGE_DATA_URI_BYTES + 64u);
        isp_eval_error_clear(&err);
        CHECK(isp_eval_html_render(&report, &images, &html, &len, &err) == ISP_EVAL_OK);
        CHECK(html != NULL);
        if (html != NULL) {
            CHECK_NOT_CONTAINS(html, "<img ");
            CHECK_CONTAINS(html, "超过大小限制");
            isp_eval_html_free(html);
            html = NULL;
        }
        isp_eval_html_images_free(&images);
        isp_eval_html_report_free(&report);
    }

    /* Cumulative embedded image bytes over the total limit fail closed with a clear error. */
    {
        isp_eval_html_report report;
        isp_eval_html_images images;
        isp_eval_html_roi_images *roi;
        size_t payload_len = 11u * 1024u * 1024u; /* 3 x 11 MiB > 32 MiB total limit */
        char *uri_a;
        char *uri_b;
        char *uri_c;

        init_min_image_report(&report, "synthetic_selfcheck");
        isp_eval_html_images_init(&images);
        add_crop_and_roi(&report, &images, "too_big");
        roi = &images.rois[images.roi_count - 1u];
        uri_a = make_huge_uri("data:image/png;base64,", 22u + payload_len);
        uri_b = make_huge_uri("data:image/png;base64,", 22u + payload_len);
        uri_c = make_huge_uri("data:image/png;base64,", 22u + payload_len);
        roi->off.present = true;
        roi->off.width = 48u;
        roi->off.height = 48u;
        roi->off.data_uri = uri_a;
        roi->on.present = true;
        roi->on.width = 48u;
        roi->on.height = 48u;
        roi->on.data_uri = uri_b;
        roi->ab.present = true;
        roi->ab.width = 100u;
        roi->ab.height = 48u;
        roi->ab.data_uri = uri_c;
        isp_eval_error_clear(&err);
        CHECK(isp_eval_html_render(&report, &images, &html, &len, &err) == ISP_EVAL_ERR_UNSUPPORTED);
        CHECK(html == NULL);
        CHECK(len == 0u);
        CHECK_CONTAINS(err.message, "total embedded image size");
        isp_eval_html_images_free(&images);
        isp_eval_html_report_free(&report);
    }
}

/* ------------------------------------------------------------------------- */
/* Topic: output (API misuse, file writing, overwrite protection)            */
/* ------------------------------------------------------------------------- */

static void test_output(void)
{
    isp_eval_html_report report;
    isp_eval_html_images images;
    isp_eval_error err;
    char *html = NULL;
    char *html2 = NULL;
    size_t len = 0;
    size_t len2 = 0;
    char path[ISP_EVAL_PATH_MAX];
    char unchanged_path[ISP_EVAL_PATH_MAX];
    char dir_path[ISP_EVAL_PATH_MAX];
    char parent_path[ISP_EVAL_PATH_MAX];
    char trailing_path[ISP_EVAL_PATH_MAX];
    char *file_data = NULL;
    size_t file_len = 0;
    char long_path[1200];
    isp_eval_html_images bad_images;

    build_image_report(&report);
    build_image_images(&images);

    /* Invalid arguments. */
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_render(NULL, NULL, &html, &len, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(html == NULL && len == 0u);
    CHECK(err.message[0] != '\0');
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_render(&report, &images, NULL, &len, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_html_render(NULL, NULL, &html, NULL, NULL) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_html_write_file(NULL, NULL, "x.html", NULL) == ISP_EVAL_ERR_INVALID_ARG);

    {
        isp_eval_html_report bad = report;
        bad.kind = ISP_EVAL_HTML_KIND_UNKNOWN;
        isp_eval_error_clear(&err);
        CHECK(isp_eval_html_render(&bad, &images, &html, &len, &err) == ISP_EVAL_ERR_INVALID_ARG);
        CHECK(html == NULL);
        CHECK_CONTAINS(err.message, "unsupported report kind");

        bad = report;
        bad.metric_count = (size_t)ISP_EVAL_HTML_MAX_METRICS + 1u;
        isp_eval_error_clear(&err);
        CHECK(isp_eval_html_render(&bad, NULL, &html, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
        CHECK(html == NULL);
        CHECK_CONTAINS(err.message, "collection count");
    }
    isp_eval_html_images_init(&bad_images);
    bad_images.roi_count = (size_t)ISP_EVAL_HTML_MAX_CROPS + 1u;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_render(&report, &bad_images, &html, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK_CONTAINS(err.message, "roi_count");
    bad_images.roi_count = 1u;
    CHECK(isp_eval_html_render(&report, &bad_images, &html, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
    isp_eval_html_images_init(&bad_images);

    /* Deterministic rendering; images may be NULL (honest placeholders); out_size optional. */
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_render(&report, &images, &html, &len, &err) == ISP_EVAL_OK);
    CHECK(html != NULL && len > 0u);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_render(&report, &images, &html2, &len2, &err) == ISP_EVAL_OK);
    CHECK(html2 != NULL);
    if (html != NULL && html2 != NULL) {
        CHECK(len == len2);
        CHECK_STR_EQ(html, html2);
    }
    isp_eval_html_free(html2);
    html2 = NULL;
    {
        char *no_images = NULL;
        isp_eval_error_clear(&err);
        CHECK(isp_eval_html_render(&report, NULL, &no_images, NULL, &err) == ISP_EVAL_OK);
        CHECK(no_images != NULL);
        if (no_images != NULL) {
            CHECK_NOT_CONTAINS(no_images, "<img ");
            CHECK_CONTAINS(no_images, "未提供嵌入图像");
            isp_eval_html_free(no_images);
        }
    }
    isp_eval_html_free(NULL);

    /* Write a new file; content matches string render byte for byte and embeds no local path. */
    test_path(path, sizeof(path), "html_report_test_output.html");
    test_path(unchanged_path, sizeof(unchanged_path), "html_report_test_unchanged.html");
    test_path(dir_path, sizeof(dir_path), "html_report_test_dir");
    test_path(parent_path, sizeof(parent_path), "html_report_no_such_parent/out.html");
    test_path(trailing_path, sizeof(trailing_path), "html_report_trailing.html");
    (void)remove(path);
    (void)remove(unchanged_path);
    (void)remove(parent_path);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_write_file(&report, &images, path, &err) == ISP_EVAL_OK);
    file_data = read_file_alloc(path, &file_len);
    CHECK(file_data != NULL);
    if (file_data != NULL && html != NULL) {
        CHECK(file_len == len);
        CHECK(memcmp(file_data, html, len) == 0);
        CHECK_NOT_CONTAINS(file_data, ISP_EVAL_HTML_REPORT_TEST_BINDIR);
        CHECK_NOT_CONTAINS(file_data, "summary.txt\">");
    }
    free(file_data);
    file_data = NULL;

    /* Refuse overwriting an existing file; original bytes stay unchanged. */
    {
        char *before = read_file_alloc(path, NULL);
        isp_eval_error_clear(&err);
        CHECK(isp_eval_html_write_file(&report, &images, path, &err) == ISP_EVAL_ERR_IO);
        CHECK_CONTAINS(err.message, "refusing to overwrite existing output file");
        {
            char *after = read_file_alloc(path, NULL);
            CHECK(before != NULL && after != NULL);
            if (before != NULL && after != NULL) {
                CHECK_STR_EQ(before, after);
            }
            free(before);
            free(after);
        }
    }

    /* Existing directory, trailing separator, empty path, too-long path, missing parent, invalid model. */
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_write_file(&report, &images, ISP_EVAL_HTML_REPORT_TEST_BINDIR, &err) == ISP_EVAL_ERR_IO);
    CHECK(err.message[0] != '\0');
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_write_file(&report, &images, ISP_EVAL_HTML_REPORT_TEST_BINDIR "/", &err) ==
          ISP_EVAL_ERR_IO);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_write_file(&report, &images, "", &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_html_write_file(&report, &images, NULL, NULL) == ISP_EVAL_ERR_INVALID_ARG);
    memset(long_path, 'a', sizeof(long_path) - 1u);
    long_path[sizeof(long_path) - 1u] = '\0';
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_write_file(&report, &images, long_path, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK_CONTAINS(err.message, "too long");
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_write_file(&report, &images, parent_path, &err) == ISP_EVAL_ERR_IO);
    {
        FILE *probe = fopen(parent_path, "rb");
        CHECK(probe == NULL);
        if (probe != NULL) {
            fclose(probe);
        }
    }
    {
        isp_eval_html_report bad = report;
        bad.kind = ISP_EVAL_HTML_KIND_UNKNOWN;
        isp_eval_error_clear(&err);
        CHECK(isp_eval_html_write_file(&bad, &images, trailing_path, &err) == ISP_EVAL_ERR_INVALID_ARG);
        {
            FILE *probe = fopen(trailing_path, "rb");
            CHECK(probe == NULL);
            if (probe != NULL) {
                fclose(probe);
            }
        }
    }

    (void)remove(path);
    isp_eval_html_free(html);
    isp_eval_html_images_free(&images);
    isp_eval_html_report_free(&report);
}

/* ------------------------------------------------------------------------- */
/* Topic: model                                                              */
/* ------------------------------------------------------------------------- */

static void test_model(void)
{
    isp_eval_html_report report;
    isp_eval_html_images images;
    char dst[8];
    size_t i;

    isp_eval_html_report_init(&report);
    CHECK(report.kind == ISP_EVAL_HTML_KIND_UNKNOWN);
    CHECK(report.metric_count == 0u && report.crop_count == 0u && report.crop_error_count == 0u &&
          report.reference_count == 0u);
    for (i = 0; i < (size_t)ISP_EVAL_HTML_MAX_METRICS; ++i) {
        isp_eval_html_metric *metric = isp_eval_html_report_add_metric(&report);
        CHECK(metric != NULL);
        CHECK(metric->valid == false);
        CHECK(metric->id[0] == '\0');
    }
    CHECK(isp_eval_html_report_add_metric(&report) == NULL);
    CHECK(report.metric_count == (size_t)ISP_EVAL_HTML_MAX_METRICS);

    CHECK(isp_eval_html_report_add_crop(&report, NULL) == NULL);
    CHECK(isp_eval_html_report_add_crop(&report, "") == NULL);
    CHECK(isp_eval_html_report_add_crop(&report, "0123456789012345678901234567890123456789012345678901234567890123") ==
          NULL);
    for (i = 0; i < (size_t)ISP_EVAL_HTML_MAX_CROPS; ++i) {
        isp_eval_html_crop_entry *crop = isp_eval_html_report_add_crop(&report, "roi");
        CHECK(crop != NULL);
        CHECK_STR_EQ(crop->roi, "roi");
        CHECK(crop->off_ref[0] == '\0');
    }
    CHECK(isp_eval_html_report_add_crop(&report, "extra") == NULL);

    for (i = 0; i < (size_t)ISP_EVAL_HTML_MAX_CROP_ERRORS; ++i) {
        CHECK(isp_eval_html_report_add_crop_error(&report) != NULL);
    }
    CHECK(isp_eval_html_report_add_crop_error(&report) == NULL);

    for (i = 0; i < (size_t)ISP_EVAL_HTML_MAX_REFERENCES; ++i) {
        CHECK(isp_eval_html_report_add_reference(&report) != NULL);
    }
    CHECK(isp_eval_html_report_add_reference(&report) == NULL);

    CHECK(isp_eval_html_copy_text(dst, sizeof(dst), "abc") == true);
    CHECK_STR_EQ(dst, "abc");
    CHECK(isp_eval_html_copy_text(dst, sizeof(dst), "1234567") == true);
    CHECK_STR_EQ(dst, "1234567");
    CHECK(isp_eval_html_copy_text(dst, sizeof(dst), "12345678") == false);
    CHECK(dst[0] == '\0');
    CHECK(isp_eval_html_copy_text(NULL, sizeof(dst), "x") == false);
    CHECK(isp_eval_html_copy_text(dst, 0u, "x") == false);
    CHECK(isp_eval_html_copy_text(dst, sizeof(dst), NULL) == false);
    isp_eval_html_report_free(&report);
    isp_eval_html_report_free(NULL);

    isp_eval_html_images_init(&images);
    CHECK(images.rois == NULL && images.roi_count == 0u && images.error[0] == '\0');
    CHECK(isp_eval_html_images_add_roi(&images, NULL) == NULL);
    CHECK(isp_eval_html_images_add_roi(&images, "") == NULL);
    CHECK(isp_eval_html_images_add_roi(&images, "0123456789012345678901234567890123456789012345678901234567890123") ==
          NULL);
    for (i = 0; i < (size_t)ISP_EVAL_HTML_MAX_CROPS; ++i) {
        isp_eval_html_roi_images *roi = isp_eval_html_images_add_roi(&images, "roi_x");
        CHECK(roi != NULL);
        if (roi != NULL) {
            CHECK_STR_EQ(roi->roi, "roi_x");
            CHECK(roi->off.present == false && roi->off.data_uri == NULL);
            roi->off.data_uri = make_string("data:image/png;base64,", "AAAA");
            roi->off.present = true;
        }
    }
    CHECK(isp_eval_html_images_add_roi(&images, "overflow") == NULL);
    CHECK(images.roi_count == (size_t)ISP_EVAL_HTML_MAX_CROPS);
    isp_eval_html_images_free(&images);
    CHECK(images.rois == NULL && images.roi_count == 0u);
    isp_eval_html_images_free(NULL);
    isp_eval_html_images_free(&images);
}

/* ------------------------------------------------------------------------- */
/* Topic: layout (responsive, dark mode, print, details, provenance)         */
/* ------------------------------------------------------------------------- */

static void test_layout(void)
{
    isp_eval_html_report report;
    isp_eval_html_images images;
    isp_eval_error err;
    char *html = NULL;
    size_t len = 0;
    size_t pos_header;
    size_t pos_benefit;
    size_t pos_missing;
    size_t pos_fields;
    size_t pos_metrics;

    build_image_report(&report);
    build_image_images(&images);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_render(&report, &images, &html, &len, &err) == ISP_EVAL_OK);
    if (html == NULL) {
        return;
    }

    CHECK_CONTAINS(html, "<meta charset=\"utf-8\">");
    CHECK_CONTAINS(html, "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">");
    CHECK_CONTAINS(html, "<meta name=\"color-scheme\" content=\"light dark\">");
    CHECK_CONTAINS(html, "<meta name=\"referrer\" content=\"no-referrer\">");
    CHECK_CONTAINS(html, "<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; img-src data:; "
                         "style-src 'unsafe-inline'; base-uri 'none'; form-action 'none'\">");
    CHECK_CONTAINS(html, "<style>");
    CHECK_CONTAINS(html, "@media (prefers-color-scheme:dark)");
    CHECK_CONTAINS(html, "@media print");
    CHECK_CONTAINS(html, "@media (max-width:640px)");
    CHECK_CONTAINS(html, "details.fold");
    CHECK_CONTAINS(html, "overflow-x:auto");
    CHECK_CONTAINS(html, "image-rendering:pixelated");
    CHECK_CONTAINS(html, ".orig-toggle:checked~.img-stage img");
    CHECK_NOT_CONTAINS(html, "<script");
    CHECK_NOT_CONTAINS(html, "<link");
    CHECK_NOT_CONTAINS(html, "@import");
    CHECK_NOT_CONTAINS(html, "url(");
    CHECK_NOT_CONTAINS(html, "http://");
    CHECK_NOT_CONTAINS(html, "https://");
    CHECK_NOT_CONTAINS(html, "<a ");
    CHECK_NOT_CONTAINS(html, "href=");
    CHECK_NOT_CONTAINS(html, "<iframe");
    CHECK_NOT_CONTAINS(html, "<object");
    CHECK_NOT_CONTAINS(html, "onclick=");
    CHECK_NOT_CONTAINS(html, "onload=");

    CHECK_CONTAINS(html, "主收益与代价摘要");
    CHECK_CONTAINS(html, "缺失证据与边界");
    CHECK_CONTAINS(html, "报告原始字段");
    CHECK_CONTAINS(html, "<details class=\"fold\" open><summary>完整指标表");
    CHECK_CONTAINS(html, "查看原尺寸");
    CHECK_CONTAINS(html, "比例说明");
    CHECK_CONTAINS(html, "</html>");

    pos_header = (size_t)(strstr(html, "主收益与代价摘要") - html);
    pos_benefit = (size_t)(strstr(html, "缺失证据与边界") - html);
    pos_missing = (size_t)(strstr(html, "报告原始字段") - html);
    pos_fields = (size_t)(strstr(html, "完整指标表（") - html);
    pos_metrics = (size_t)(strstr(html, "</footer>") - html);
    CHECK(strstr(html, "主收益与代价摘要") != NULL && strstr(html, "缺失证据与边界") != NULL &&
          strstr(html, "报告原始字段") != NULL && strstr(html, "完整指标表（") != NULL &&
          strstr(html, "</footer>") != NULL);
    CHECK(pos_header < pos_benefit && pos_benefit < pos_missing && pos_missing < pos_fields && pos_fields < pos_metrics);

    isp_eval_html_free(html);
    html = NULL;
    isp_eval_html_images_free(&images);

    /* Provenance variants must be clear and never claim synthetic/hardware pass. */
    set_text(report.provenance, sizeof(report.provenance), "real_device");
    set_text(report.data_note, sizeof(report.data_note), "real device ISP output comparison");
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_render(&report, NULL, &html, &len, &err) == ISP_EVAL_OK);
    if (html != NULL) {
        CHECK_CONTAINS(html, "来源声明 real_device（未核验）");
        CHECK_CONTAINS(html, "来源声明 real_device（工具不核验来源）");
        CHECK_CONTAINS(html, "real device ISP output comparison");
        CHECK_NOT_CONTAINS(html, "合成自检 · 非真机/非硬件验收");
        CHECK_NOT_CONTAINS(html, "合成自检（synthetic_selfcheck）");
        isp_eval_html_free(html);
        html = NULL;
    }

    set_text(report.provenance, sizeof(report.provenance), "custom_source<x>");
    isp_eval_html_free(html);
    html = NULL;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_render(&report, NULL, &html, &len, &err) == ISP_EVAL_OK);
    if (html != NULL) {
        CHECK_CONTAINS(html, "来源声明未验证");
        CHECK_CONTAINS(html, "custom_source&lt;x&gt;");
        CHECK_NOT_CONTAINS(html, "custom_source<x>");
        isp_eval_html_free(html);
        html = NULL;
    }
    isp_eval_html_report_free(&report);

    /* Trace layout: no crop/image section at all. */
    build_trace_report(&report);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_render(&report, NULL, &html, &len, &err) == ISP_EVAL_OK);
    if (html != NULL) {
        CHECK_CONTAINS(html, "@media print");
        CHECK_CONTAINS(html, "@media (prefers-color-scheme:dark)");
        CHECK_NOT_CONTAINS(html, "<img ");
        CHECK_NOT_CONTAINS(html, "局部图像对照");
        CHECK_CONTAINS(html, "三轴结论与代价（分列）");
        CHECK_CONTAINS(html, "缺失证据与边界");
        isp_eval_html_free(html);
        html = NULL;
    }
    isp_eval_html_report_free(&report);
}

int main(int argc, char **argv)
{
    const char *topic = (argc == 2) ? argv[1] : "";

    if (strcmp(topic, "image") == 0) {
        test_image();
    } else if (strcmp(topic, "trace") == 0) {
        test_trace();
    } else if (strcmp(topic, "escape") == 0) {
        test_escape();
    } else if (strcmp(topic, "assets") == 0) {
        test_assets();
    } else if (strcmp(topic, "output") == 0) {
        test_output();
    } else if (strcmp(topic, "model") == 0) {
        test_model();
    } else if (strcmp(topic, "layout") == 0) {
        test_layout();
    } else {
        fprintf(stderr, "usage: %s <image|trace|escape|assets|output|model|layout>\n",
                (argc > 0 && argv[0] != NULL) ? argv[0] : "test_html_report");
        return 2;
    }

    if (g_failures != 0) {
        fprintf(stderr, "html report test [%s]: %d checks, %d FAILED\n", topic, g_checks, g_failures);
        return 1;
    }
    printf("html report test [%s]: %d checks passed\n", topic, g_checks);
    return 0;
}
