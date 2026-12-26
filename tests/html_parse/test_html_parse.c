/*
 * Unit tests for the v0.6 offline HTML report parser stream
 * (src/html_parse / isp_eval_html_parse_directory).
 *
 * Pure C11 + standard C library. Fixtures are written only under the test
 * build directory and cleaned up after each case. Covers image `run` and
 * trace summaries, RFC4180 metrics.csv escaping/quoting, numeric precision
 * and invalid metrics, UTF-8/long text boundaries, resource limits,
 * missing/inconsistent inputs and the "read only summary.txt + metrics.csv"
 * boundary.
 */
#include "isp_eval/html_report.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#ifndef ISP_EVAL_HTML_PARSE_TEST_BINDIR
#define ISP_EVAL_HTML_PARSE_TEST_BINDIR "."
#endif

static int g_checks = 0;
static int g_failures = 0;
static const char *g_topic = "test";
static unsigned g_case_seq = 0;
static char g_case_dir[700];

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

static int make_dir(const char *path)
{
#ifdef _WIN32
    return _mkdir(path);
#else
    return mkdir(path, 0777);
#endif
}

static int remove_dir(const char *path)
{
#ifdef _WIN32
    return _rmdir(path);
#else
    return rmdir(path);
#endif
}

static void path_at(char *buf, size_t cap, const char *leaf)
{
    int written = snprintf(buf, cap, "%s/%s", g_case_dir, leaf);

    if (written < 0 || (size_t)written >= cap) {
        fprintf(stderr, "test setup error: path too long\n");
        exit(2);
    }
}

static void write_leaf_bytes(const char *leaf, const void *data, size_t len)
{
    char path[800];
    FILE *fp;

    path_at(path, sizeof(path), leaf);
    fp = fopen(path, "wb");
    if (fp == NULL) {
        fprintf(stderr, "test setup error: cannot write %s\n", path);
        exit(2);
    }
    if (len > 0u && fwrite(data, 1u, len, fp) != len) {
        (void)fclose(fp);
        fprintf(stderr, "test setup error: short write %s\n", path);
        exit(2);
    }
    if (fclose(fp) != 0) {
        fprintf(stderr, "test setup error: close failed %s\n", path);
        exit(2);
    }
}

static void remove_leaf(const char *leaf)
{
    char path[800];
    path_at(path, sizeof(path), leaf);
    (void)remove(path);
    (void)remove_dir(path);
}

static void prepare_case(const char *name)
{
    int written;

    written = snprintf(g_case_dir, sizeof(g_case_dir), "%s/hp_%s_%u_%s", ISP_EVAL_HTML_PARSE_TEST_BINDIR, g_topic,
                       ++g_case_seq, name);
    if (written < 0 || (size_t)written >= sizeof(g_case_dir)) {
        fprintf(stderr, "test setup error: case path too long\n");
        exit(2);
    }
    remove_leaf("summary.txt");
    remove_leaf("metrics.csv");
    (void)remove_dir(g_case_dir);
    if (make_dir(g_case_dir) != 0) {
        fprintf(stderr, "test setup error: cannot create %s\n", g_case_dir);
        exit(2);
    }
}

static void cleanup_case(void)
{
    remove_leaf("summary.txt");
    remove_leaf("metrics.csv");
    (void)remove_dir(g_case_dir);
}

static void cleanup_extra(const char *leaf)
{
    remove_leaf(leaf);
}

static void write_summary_text(const char *text)
{
    write_leaf_bytes("summary.txt", text, strlen(text));
}

static void write_metrics_text(const char *text)
{
    write_leaf_bytes("metrics.csv", text, strlen(text));
}

static isp_eval_status parse_current(isp_eval_html_report *report, isp_eval_error *err)
{
    isp_eval_html_report_init(report);
    isp_eval_error_clear(err);
    return isp_eval_html_parse_directory(g_case_dir, report, err);
}

static void expect_status_raw(const char *name, const void *summary, size_t summary_len, const void *metrics,
                              size_t metrics_len, isp_eval_status expected)
{
    isp_eval_html_report report;
    isp_eval_error err;
    isp_eval_status status;

    prepare_case(name);
    if (summary != NULL) {
        write_leaf_bytes("summary.txt", summary, summary_len);
    }
    if (metrics != NULL) {
        write_leaf_bytes("metrics.csv", metrics, metrics_len);
    }
    status = parse_current(&report, &err);
    ++g_checks;
    if (status != expected) {
        ++g_failures;
        fprintf(stderr, "FAIL %s:%d: case '%s' expected status %d got %d (%s)\n", __FILE__, __LINE__, name,
                (int)expected, (int)status, err.message[0] != '\0' ? err.message : "(no message)");
    } else if (expected != ISP_EVAL_OK && err.message[0] == '\0') {
        ++g_failures;
        fprintf(stderr, "FAIL %s:%d: case '%s' failed without an error message\n", __FILE__, __LINE__, name);
    }
    cleanup_case();
}

static void expect_status(const char *name, const char *summary, const char *metrics, isp_eval_status expected)
{
    expect_status_raw(name, summary, summary != NULL ? strlen(summary) : 0u, metrics,
                      metrics != NULL ? strlen(metrics) : 0u, expected);
}

static char *mutate(const char *src, const char *old_text, const char *new_text)
{
    const char *hit = strstr(src, old_text);
    size_t src_len = strlen(src);
    size_t old_len = strlen(old_text);
    size_t new_len = strlen(new_text);
    size_t out_len;
    char *out;

    if (hit == NULL) {
        fprintf(stderr, "test setup error: mutation target [%s] not found\n", old_text);
        exit(2);
    }
    out_len = src_len - old_len + new_len;
    out = (char *)malloc(out_len + 1u);
    if (out == NULL) {
        fprintf(stderr, "test setup error: out of memory\n");
        exit(2);
    }
    memcpy(out, src, (size_t)(hit - src));
    memcpy(out + (size_t)(hit - src), new_text, new_len);
    memcpy(out + (size_t)(hit - src) + new_len, hit + old_len, src_len - (size_t)(hit - src) - old_len + 1u);
    return out;
}

static char *replace_top_line(const char *src, const char *key, const char *value)
{
    size_t klen = strlen(key);
    size_t vlen = strlen(value);
    const char *p = src;
    const char *line_start = NULL;
    const char *line_end;
    size_t out_len;
    char *out;

    while ((p = strstr(p, key)) != NULL) {
        if ((p == src || p[-1] == '\n') && strncmp(p, key, klen) == 0 && p[klen] == ':') {
            line_start = p;
            break;
        }
        p += klen;
    }
    if (line_start == NULL) {
        fprintf(stderr, "test setup error: top line [%s] not found\n", key);
        exit(2);
    }
    line_end = strchr(line_start, '\n');
    if (line_end == NULL) {
        fprintf(stderr, "test setup error: top line [%s] has no newline\n", key);
        exit(2);
    }
    out_len = (size_t)(line_start - src) + klen + 2u + vlen + 1u + strlen(line_end + 1);
    out = (char *)malloc(out_len + 1u);
    if (out == NULL) {
        fprintf(stderr, "test setup error: out of memory\n");
        exit(2);
    }
    {
        size_t off = 0u;
        memcpy(out + off, src, (size_t)(line_start - src));
        off += (size_t)(line_start - src);
        memcpy(out + off, key, klen);
        off += klen;
        out[off++] = ':';
        out[off++] = ' ';
        memcpy(out + off, value, vlen);
        off += vlen;
        out[off++] = '\n';
        memcpy(out + off, line_end + 1, strlen(line_end + 1) + 1u);
    }
    return out;
}

static void append_fmt(char *buf, size_t cap, size_t *len, const char *fmt, ...)
{
    va_list ap;
    int written;

    if (*len >= cap) {
        fprintf(stderr, "test setup error: buffer overflow\n");
        exit(2);
    }
    va_start(ap, fmt);
    written = vsnprintf(buf + *len, cap - *len, fmt, ap);
    va_end(ap);
    if (written < 0 || (size_t)written >= cap - *len) {
        fprintf(stderr, "test setup error: truncated test buffer\n");
        exit(2);
    }
    *len += (size_t)written;
}

static char *repeat_char(char c, size_t n)
{
    char *out = (char *)malloc(n + 1u);

    if (out == NULL) {
        fprintf(stderr, "test setup error: out of memory\n");
        exit(2);
    }
    memset(out, (unsigned char)c, n);
    out[n] = '\0';
    return out;
}

static char *build_simple_summary(const char *module, const char *metric_line)
{
    const size_t cap = 8192u;
    char *buf = (char *)malloc(cap);
    size_t len = 0u;

    if (buf == NULL) {
        fprintf(stderr, "test setup error: out of memory\n");
        exit(2);
    }
    append_fmt(buf, cap, &len,
               "case_id: simple_case\n"
               "module: %s\n"
               "scene: simple_scene\n"
               "provenance: synthetic_selfcheck\n"
               "data_note: synthetic self-check only; does not validate a real ISP or real-device image quality\n"
               "source_id: s\n"
               "source_frames: f\n"
               "exposure_group: single\n"
               "arm_a_config: a\n"
               "arm_b_config: b\n"
               "switch_confirmed: yes\n"
               "evaluator_version: v\n"
               "contract_version: 1\n"
               "verdict: unverified\n"
               "verdict_reason: r\n"
               "side_effect: unmeasured\n"
               "side_effect_note: n\n"
               "crop_frame_offset: 0\n"
               "metrics:\n",
               module);
    if (metric_line != NULL) {
        append_fmt(buf, cap, &len, "%s\n", metric_line);
    }
    append_fmt(buf, cap, &len, "crops:\n");
    return buf;
}

static char *build_csv_with_rows(const char *rows)
{
    const char *header =
        "module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason\n";
    size_t len = strlen(header) + strlen(rows);
    char *out = (char *)malloc(len + 1u);

    if (out == NULL) {
        fprintf(stderr, "test setup error: out of memory\n");
        exit(2);
    }
    memcpy(out, header, strlen(header));
    memcpy(out + strlen(header), rows, strlen(rows) + 1u);
    return out;
}

/* ------------------------------------------------------------------------- */
/* Base fixtures                                                             */
/* ------------------------------------------------------------------------- */

static const char k_image_summary[] =
    "case_id: unit_image_case\n"
    "module: color_transform\n"
    "scene: unit_scene_测试\n"
    "provenance: synthetic_selfcheck\n"
    "data_note: synthetic self-check only; does not validate a real ISP or real-device image quality\n"
    "source_id: source_a\n"
    "source_frames: frame 0\n"
    "exposure_group: single\n"
    "arm_a_config: off=identity\n"
    "arm_b_config: on=candidate\n"
    "switch_confirmed: yes\n"
    "evaluator_version: isp-eval 0.5.0+git.83bd741\n"
    "contract_version: 1\n"
    "verdict: improved\n"
    "verdict_reason: target_improved\n"
    "side_effect: clean\n"
    "side_effect_note: guard measured clean\n"
    "crop_frame_offset: 0\n"
    "metrics:\n"
    "metric: target_metric | 主目标指标, \"quoted\" | role=target | direction=lower_is_better | unit=code8 | "
    "a=1.25 | b=0.5 | delta=-0.75 | valid=true | reason=-\n"
    "metric: invalid_metric | 无效指标 | role=side_effect | direction=higher_is_better | unit=count | "
    "a=n/a | b=n/a | delta=n/a | valid=false | reason=missing_roi:guard\n"
    "metric: precision_metric | 精度指标 | role=side_effect | direction=none | unit=code8 | "
    "a=1.23457e-05 | b=-2.5e+06 | delta=-2500000 | valid=true | reason=-\n"
    "crops:\n"
    "crop: color_bars off=crops/color_bars_off.ppm on=crops/color_bars_on.ppm ab=crops/color_bars_ab.ppm "
    "diff=crops/color_bars_diff.ppm\n"
    "crop_error: range_guard: invalid_roi: roi 'range_guard' out of bounds (96x64 frame)\n"
    "crop_error: ab_mismatch: matrix bt709 != bt601\n";

static const char k_image_csv[] =
    "module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason\n"
    "color_transform,target_metric,\"主目标指标, \"\"quoted\"\"\",target,lower_is_better,code8,1.25,0.5,-0.75,true,\n"
    "color_transform,invalid_metric,\"无效\"\"指标\",side_effect,higher_is_better,count,,,,false,missing_roi:guard\n"
    "color_transform,precision_metric,精度指标,side_effect,none,code8,1.23457e-05,-2.5e+06,-2500000,true,\n";

static const char k_trace_summary[] =
    "trace_schema: 1\n"
    "module: ae_control\n"
    "trace_id: example_ae_control\n"
    "source: synthetic_trace_example/logs\n"
    "device: example-device-fw-0.0\n"
    "scene: light_step_target_luma\n"
    "provenance: synthetic_selfcheck\n"
    "data_note: synthetic self-check only; does not validate a real ISP or real-device image quality, and is not "
    "hardware acceptance or a real device record\n"
    "time_basis: relative_ms\n"
    "sync_tolerance_ms: 100\n"
    "frame_count: 16\n"
    "event_count: 2\n"
    "reference_count: 2\n"
    "log_format: valid\n"
    "log_format_reason: all_format_checks_passed\n"
    "controlled_ab: improved\n"
    "controlled_ab_reason: target_improved:ae_settle_time_ms=120.000->40.000\n"
    "hardware_evidence: unverified\n"
    "hardware_evidence_reason: synthetic_selfcheck_hardware_evidence_unverified\n"
    "side_effect: clean\n"
    "side_effect_note: guard_clean:ae_oscillation_count=0->0\n"
    "references:\n"
    "reference: target_luma | kind=target_luma | present=yes | valid=yes | independent=yes | "
    "source=synthetic_reference/ae_control/target_luma | value=128 | unit=code8 | time_ms=1000 | missing_reason=-\n"
    "reference: aux_ref | kind=aux | present=no | valid=no | independent=unknown | source= | value=n/a | unit=- | "
    "time_ms=n/a | missing_reason=missing_reference:aux\n"
    "missing_fields: col_a;col_b\n"
    "frame_reference_missing: -\n"
    "metrics:\n"
    "metric: ae_settle_time_ms | AE perturbation settle time | role=target | direction=lower_is_better | unit=ms | "
    "a=120 | b=40 | delta=-80 | valid=true | reason=-\n"
    "metric: ae_luma_error | 亮度误差 | role=target | direction=lower_is_better | unit=code8 | "
    "a=11.8333 | b=6.66667 | delta=-5.16667 | valid=true | reason=-\n"
    "metric: ae_oscillation_count | AE post-perturbation oscillation count | role=side_effect | "
    "direction=lower_is_better | unit=count | a=0 | b=0 | delta=0 | valid=true | reason=-\n";

static const char k_trace_csv[] =
    "module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason\n"
    "ae_control,ae_settle_time_ms,AE perturbation settle time,target,lower_is_better,ms,120,40,-80,true,\n"
    "ae_control,ae_luma_error,亮度误差,target,lower_is_better,code8,11.8333,6.66667,-5.16667,true,\n"
    "ae_control,ae_oscillation_count,AE post-perturbation oscillation count,side_effect,lower_is_better,count,"
    "0,0,0,true,\n";

/* ------------------------------------------------------------------------- */
/* Image run tests                                                           */
/* ------------------------------------------------------------------------- */

static void test_image_topic(void)
{
    isp_eval_html_report report;
    isp_eval_error err;
    isp_eval_status status;

    prepare_case("full");
    write_summary_text(k_image_summary);
    write_metrics_text(k_image_csv);
    status = parse_current(&report, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(report.kind == ISP_EVAL_HTML_KIND_IMAGE_RUN);
    CHECK_STR_EQ(report.case_id, "unit_image_case");
    CHECK_STR_EQ(report.module, "color_transform");
    CHECK_STR_EQ(report.scene, "unit_scene_测试");
    CHECK_STR_EQ(report.provenance, "synthetic_selfcheck");
    CHECK_STR_EQ(report.data_note,
                 "synthetic self-check only; does not validate a real ISP or real-device image quality");
    CHECK_STR_EQ(report.source_id, "source_a");
    CHECK_STR_EQ(report.source_frames, "frame 0");
    CHECK_STR_EQ(report.exposure_group, "single");
    CHECK_STR_EQ(report.arm_a_config, "off=identity");
    CHECK_STR_EQ(report.arm_b_config, "on=candidate");
    CHECK_STR_EQ(report.switch_confirmed, "yes");
    CHECK_STR_EQ(report.evaluator_version, "isp-eval 0.5.0+git.83bd741");
    CHECK_STR_EQ(report.contract_version, "1");
    CHECK_STR_EQ(report.verdict, "improved");
    CHECK_STR_EQ(report.verdict_reason, "target_improved");
    CHECK_STR_EQ(report.side_effect, "clean");
    CHECK_STR_EQ(report.side_effect_note, "guard measured clean");
    CHECK_STR_EQ(report.crop_frame_offset, "0");
    CHECK(report.metric_count == 3u);
    CHECK_STR_EQ(report.metrics[0].id, "target_metric");
    CHECK_STR_EQ(report.metrics[0].label, "主目标指标, \"quoted\"");
    CHECK_STR_EQ(report.metrics[0].role, "target");
    CHECK_STR_EQ(report.metrics[0].direction, "lower_is_better");
    CHECK_STR_EQ(report.metrics[0].unit, "code8");
    CHECK(report.metrics[0].valid == true);
    CHECK_STR_EQ(report.metrics[0].a_value, "1.25");
    CHECK_STR_EQ(report.metrics[0].b_value, "0.5");
    CHECK_STR_EQ(report.metrics[0].delta, "-0.75");
    CHECK_STR_EQ(report.metrics[0].invalid_reason, "");
    CHECK_STR_EQ(report.metrics[1].id, "invalid_metric");
    CHECK_STR_EQ(report.metrics[1].label, "无效\"指标");
    CHECK(report.metrics[1].valid == false);
    CHECK_STR_EQ(report.metrics[1].a_value, "");
    CHECK_STR_EQ(report.metrics[1].b_value, "");
    CHECK_STR_EQ(report.metrics[1].delta, "");
    CHECK_STR_EQ(report.metrics[1].invalid_reason, "missing_roi:guard");
    CHECK_STR_EQ(report.metrics[2].id, "precision_metric");
    CHECK_STR_EQ(report.metrics[2].a_value, "1.23457e-05");
    CHECK_STR_EQ(report.metrics[2].b_value, "-2.5e+06");
    CHECK_STR_EQ(report.metrics[2].delta, "-2500000");
    CHECK_STR_EQ(report.metrics[2].direction, "none");
    CHECK(report.crop_count == 1u);
    CHECK_STR_EQ(report.crops[0].roi, "color_bars");
    CHECK_STR_EQ(report.crops[0].off_ref, "crops/color_bars_off.ppm");
    CHECK_STR_EQ(report.crops[0].on_ref, "crops/color_bars_on.ppm");
    CHECK_STR_EQ(report.crops[0].ab_ref, "crops/color_bars_ab.ppm");
    CHECK_STR_EQ(report.crops[0].diff_ref, "crops/color_bars_diff.ppm");
    CHECK(report.crop_error_count == 2u);
    CHECK_STR_EQ(report.crop_errors[0].roi, "range_guard");
    CHECK_STR_EQ(report.crop_errors[0].reason, "invalid_roi: roi 'range_guard' out of bounds (96x64 frame)");
    CHECK_STR_EQ(report.crop_errors[1].roi, "");
    CHECK_STR_EQ(report.crop_errors[1].reason, "ab_mismatch: matrix bt709 != bt601");
    CHECK(report.reference_count == 0u);
    cleanup_case();

    /* No metrics and no crops: valid report with honest empty collections. */
    {
        char *empty_summary =
            build_simple_summary("color_transform", NULL);
        char *header_only =
            build_csv_with_rows("");
        prepare_case("empty_collections");
        write_summary_text(empty_summary);
        write_metrics_text(header_only);
        CHECK(parse_current(&report, &err) == ISP_EVAL_OK);
        CHECK(report.kind == ISP_EVAL_HTML_KIND_IMAGE_RUN);
        CHECK_STR_EQ(report.case_id, "simple_case");
        CHECK_STR_EQ(report.provenance, "synthetic_selfcheck");
        CHECK_STR_EQ(report.switch_confirmed, "yes");
        CHECK_STR_EQ(report.verdict, "unverified");
        CHECK_STR_EQ(report.side_effect, "unmeasured");
        CHECK(report.metric_count == 0u);
        CHECK(report.crop_count == 0u);
        CHECK(report.crop_error_count == 0u);
        cleanup_case();
        free(empty_summary);
        free(header_only);
    }

    /* Empty crops section with a metric; max u32 crop offset accepted. */
    {
        char *summary =
            replace_top_line(k_image_summary, "crop_frame_offset", "4294967295");
        char *s2 = mutate(summary,
                          "crop: color_bars off=crops/color_bars_off.ppm on=crops/color_bars_on.ppm "
                          "ab=crops/color_bars_ab.ppm diff=crops/color_bars_diff.ppm\n"
                          "crop_error: range_guard: invalid_roi: roi 'range_guard' out of bounds (96x64 frame)\n"
                          "crop_error: ab_mismatch: matrix bt709 != bt601\n",
                          "");
        prepare_case("no_crops");
        write_summary_text(s2);
        write_metrics_text(k_image_csv);
        CHECK(parse_current(&report, &err) == ISP_EVAL_OK);
        CHECK_STR_EQ(report.crop_frame_offset, "4294967295");
        CHECK(report.metric_count == 3u);
        CHECK(report.crop_count == 0u);
        CHECK(report.crop_error_count == 0u);
        cleanup_case();
        free(s2);
        free(summary);
    }

    /* Whole-report vs per-ROI crop_error shapes. */
    {
        char *s = mutate(k_image_summary,
                         "crop_error: range_guard: invalid_roi: roi 'range_guard' out of bounds (96x64 frame)\n"
                         "crop_error: ab_mismatch: matrix bt709 != bt601\n",
                         "crop_error: crops path exists and is not a directory\n"
                         "crop_error: wall: cannot write crop PPM files\n");
        prepare_case("crop_error_shapes");
        write_summary_text(s);
        write_metrics_text(k_image_csv);
        CHECK(parse_current(&report, &err) == ISP_EVAL_OK);
        CHECK(report.crop_error_count == 2u);
        CHECK_STR_EQ(report.crop_errors[0].roi, "");
        CHECK_STR_EQ(report.crop_errors[0].reason, "crops path exists and is not a directory");
        CHECK_STR_EQ(report.crop_errors[1].roi, "wall");
        CHECK_STR_EQ(report.crop_errors[1].reason, "cannot write crop PPM files");
        cleanup_case();
        free(s);
    }

    /* Optional trailing note lines are allowed (contract 6.1). */
    {
        char *with_note =
            mutate(k_image_summary, "crop_error: ab_mismatch: matrix bt709 != bt601\n",
                   "crop_error: ab_mismatch: matrix bt709 != bt601\nnote: supplementary note\n");
        prepare_case("note_lines");
        write_summary_text(with_note);
        write_metrics_text(k_image_csv);
        CHECK(parse_current(&report, &err) == ISP_EVAL_OK);
        CHECK(report.metric_count == 3u);
        cleanup_case();
        free(with_note);
    }
}

/* ------------------------------------------------------------------------- */
/* Trace tests                                                               */
/* ------------------------------------------------------------------------- */

static void test_trace_topic(void)
{
    isp_eval_html_report report;
    isp_eval_error err;
    isp_eval_status status;
    char *s;
    char *c;

    prepare_case("full");
    write_summary_text(k_trace_summary);
    write_metrics_text(k_trace_csv);
    status = parse_current(&report, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(report.kind == ISP_EVAL_HTML_KIND_TRACE);
    CHECK_STR_EQ(report.case_id, "example_ae_control");
    CHECK_STR_EQ(report.module, "ae_control");
    CHECK_STR_EQ(report.trace_source, "synthetic_trace_example/logs");
    CHECK_STR_EQ(report.device, "example-device-fw-0.0");
    CHECK_STR_EQ(report.scene, "light_step_target_luma");
    CHECK_STR_EQ(report.provenance, "synthetic_selfcheck");
    CHECK_STR_EQ(report.data_note,
                 "synthetic self-check only; does not validate a real ISP or real-device image quality, and is not "
                 "hardware acceptance or a real device record");
    CHECK_STR_EQ(report.trace_schema, "1");
    CHECK_STR_EQ(report.time_basis, "relative_ms");
    CHECK_STR_EQ(report.sync_tolerance_ms, "100");
    CHECK_STR_EQ(report.frame_count, "16");
    CHECK_STR_EQ(report.event_count, "2");
    CHECK_STR_EQ(report.reference_count_text, "2");
    CHECK_STR_EQ(report.log_format, "valid");
    CHECK_STR_EQ(report.log_format_reason, "all_format_checks_passed");
    CHECK_STR_EQ(report.controlled_ab, "improved");
    CHECK_STR_EQ(report.controlled_ab_reason, "target_improved:ae_settle_time_ms=120.000->40.000");
    CHECK_STR_EQ(report.hardware_evidence, "unverified");
    CHECK_STR_EQ(report.hardware_evidence_reason, "synthetic_selfcheck_hardware_evidence_unverified");
    CHECK_STR_EQ(report.side_effect, "clean");
    CHECK_STR_EQ(report.side_effect_note, "guard_clean:ae_oscillation_count=0->0");
    CHECK_STR_EQ(report.missing_fields, "col_a;col_b");
    CHECK_STR_EQ(report.frame_reference_missing, "-");
    CHECK(report.crop_count == 0u);
    CHECK(report.crop_error_count == 0u);
    CHECK(report.reference_count == 2u);
    CHECK_STR_EQ(report.references[0].name, "target_luma");
    CHECK_STR_EQ(report.references[0].kind, "target_luma");
    CHECK_STR_EQ(report.references[0].present, "yes");
    CHECK_STR_EQ(report.references[0].valid, "yes");
    CHECK_STR_EQ(report.references[0].independent, "yes");
    CHECK_STR_EQ(report.references[0].source, "synthetic_reference/ae_control/target_luma");
    CHECK(report.references[0].has_value == true);
    CHECK_STR_EQ(report.references[0].value, "128");
    CHECK_STR_EQ(report.references[0].unit, "code8");
    CHECK(report.references[0].has_time_ms == true);
    CHECK_STR_EQ(report.references[0].time_ms, "1000");
    CHECK_STR_EQ(report.references[0].missing_reason, "-");
    CHECK_STR_EQ(report.references[1].name, "aux_ref");
    CHECK_STR_EQ(report.references[1].kind, "aux");
    CHECK_STR_EQ(report.references[1].present, "no");
    CHECK_STR_EQ(report.references[1].valid, "no");
    CHECK_STR_EQ(report.references[1].independent, "unknown");
    CHECK_STR_EQ(report.references[1].source, "");
    CHECK(report.references[1].has_value == false);
    CHECK_STR_EQ(report.references[1].value, "n/a");
    CHECK_STR_EQ(report.references[1].unit, "-");
    CHECK(report.references[1].has_time_ms == false);
    CHECK_STR_EQ(report.references[1].time_ms, "n/a");
    CHECK_STR_EQ(report.references[1].missing_reason, "missing_reference:aux");
    CHECK(report.metric_count == 3u);
    CHECK_STR_EQ(report.metrics[0].id, "ae_settle_time_ms");
    CHECK_STR_EQ(report.metrics[1].label, "亮度误差");
    CHECK_STR_EQ(report.metrics[1].a_value, "11.8333");
    CHECK_STR_EQ(report.metrics[2].role, "side_effect");
    CHECK_STR_EQ(report.metrics[2].direction, "lower_is_better");
    cleanup_case();

    /* references: (none) sentinel with reference_count 0 and no metrics. */
    s = mutate(k_trace_summary, "reference_count: 2", "reference_count: 0");
    {
        char *s2 = mutate(s,
                          "reference: target_luma | kind=target_luma | present=yes | valid=yes | independent=yes | "
                          "source=synthetic_reference/ae_control/target_luma | value=128 | unit=code8 | time_ms=1000 | "
                          "missing_reason=-\n"
                          "reference: aux_ref | kind=aux | present=no | valid=no | independent=unknown | source= | "
                          "value=n/a | unit=- | time_ms=n/a | missing_reason=missing_reference:aux\n",
                          "reference: (none)\n");
        char *s3 = mutate(s2,
                          "metric: ae_settle_time_ms | AE perturbation settle time | role=target | "
                          "direction=lower_is_better | unit=ms | a=120 | b=40 | delta=-80 | valid=true | reason=-\n"
                          "metric: ae_luma_error | 亮度误差 | role=target | direction=lower_is_better | unit=code8 | "
                          "a=11.8333 | b=6.66667 | delta=-5.16667 | valid=true | reason=-\n"
                          "metric: ae_oscillation_count | AE post-perturbation oscillation count | role=side_effect | "
                          "direction=lower_is_better | unit=count | a=0 | b=0 | delta=0 | valid=true | reason=-\n",
                          "");
        c = build_csv_with_rows("");
        prepare_case("none_references");
        write_summary_text(s3);
        write_metrics_text(c);
        CHECK(parse_current(&report, &err) == ISP_EVAL_OK);
        CHECK(report.reference_count == 0u);
        CHECK_STR_EQ(report.reference_count_text, "0");
        CHECK(report.metric_count == 0u);
        CHECK_STR_EQ(report.missing_fields, "col_a;col_b");
        cleanup_case();
        free(c);
        free(s3);
        free(s2);
    }
    free(s);

    /* Empty references section with reference_count 0 is tolerated. */
    s = mutate(k_trace_summary, "reference_count: 2", "reference_count: 0");
    {
        char *s2 = mutate(s,
                          "reference: target_luma | kind=target_luma | present=yes | valid=yes | independent=yes | "
                          "source=synthetic_reference/ae_control/target_luma | value=128 | unit=code8 | time_ms=1000 | "
                          "missing_reason=-\n"
                          "reference: aux_ref | kind=aux | present=no | valid=no | independent=unknown | source= | "
                          "value=n/a | unit=- | time_ms=n/a | missing_reason=missing_reference:aux\n",
                          "");
        prepare_case("empty_references");
        write_summary_text(s2);
        write_metrics_text(k_trace_csv);
        CHECK(parse_current(&report, &err) == ISP_EVAL_OK);
        CHECK(report.reference_count == 0u);
        cleanup_case();
        free(s2);
    }
    free(s);

    /* Alternative trace enum values and custom provenance. */
    s = mutate(k_trace_summary, "provenance: synthetic_selfcheck", "provenance: custom_source");
    {
        char *s2 = mutate(s, "log_format: valid", "log_format: invalid");
        char *s3 = mutate(s2, "controlled_ab: improved", "controlled_ab: no_significant_change");
        char *s4 = mutate(s3, "hardware_evidence: unverified", "hardware_evidence: contradicted");
        char *s5 = mutate(s4, "side_effect: clean", "side_effect: cost");
        prepare_case("alt_enums");
        write_summary_text(s5);
        write_metrics_text(k_trace_csv);
        CHECK(parse_current(&report, &err) == ISP_EVAL_OK);
        CHECK_STR_EQ(report.provenance, "custom_source");
        CHECK_STR_EQ(report.log_format, "invalid");
        CHECK_STR_EQ(report.controlled_ab, "no_significant_change");
        CHECK_STR_EQ(report.hardware_evidence, "contradicted");
        CHECK_STR_EQ(report.side_effect, "cost");
        cleanup_case();
        free(s5);
        free(s4);
        free(s3);
        free(s2);
    }
    free(s);

    /* device_record provenance, confirmed hardware evidence, invalid metric. */
    s = mutate(k_trace_summary, "provenance: synthetic_selfcheck", "provenance: device_record");
    {
        char *s2 = mutate(s, "hardware_evidence: unverified", "hardware_evidence: confirmed");
        char *s3 = mutate(s2, "controlled_ab: improved", "controlled_ab: unverified");
        char *s4 = mutate(s3,
                          "metric: ae_luma_error | 亮度误差 | role=target | direction=lower_is_better | unit=code8 | "
                          "a=11.8333 | b=6.66667 | delta=-5.16667 | valid=true | reason=-\n",
                          "metric: ae_luma_error | 亮度误差 | role=target | direction=lower_is_better | unit=code8 | "
                          "a=n/a | b=n/a | delta=n/a | valid=false | reason=missing_observation_column:ae_control_luma\n");
        char *c2 = mutate(k_trace_csv,
                          "ae_control,ae_luma_error,亮度误差,target,lower_is_better,code8,11.8333,6.66667,-5.16667,true,\n",
                          "ae_control,ae_luma_error,亮度误差,target,lower_is_better,code8,,,,false,"
                          "missing_observation_column:ae_control_luma\n");
        prepare_case("device_record_invalid_metric");
        write_summary_text(s4);
        write_metrics_text(c2);
        CHECK(parse_current(&report, &err) == ISP_EVAL_OK);
        CHECK_STR_EQ(report.provenance, "device_record");
        CHECK_STR_EQ(report.hardware_evidence, "confirmed");
        CHECK_STR_EQ(report.controlled_ab, "unverified");
        CHECK(report.metrics[1].valid == false);
        CHECK_STR_EQ(report.metrics[1].a_value, "");
        CHECK_STR_EQ(report.metrics[1].b_value, "");
        CHECK_STR_EQ(report.metrics[1].delta, "");
        CHECK_STR_EQ(report.metrics[1].invalid_reason, "missing_observation_column:ae_control_luma");
        cleanup_case();
        free(c2);
        free(s4);
        free(s3);
        free(s2);
    }
    free(s);
}

/* ------------------------------------------------------------------------- */
/* CSV RFC4180 / authoritative text tests                                    */
/* ------------------------------------------------------------------------- */

static void test_csv_topic(void)
{
    isp_eval_html_report report;
    isp_eval_error err;
    char *s;

    {
        const char *summary =
            "case_id: csv_case\n"
            "module: gamma\n"
            "scene: csv_scene\n"
            "provenance: synthetic_selfcheck\n"
            "data_note: note\n"
            "source_id: s\n"
            "source_frames: f\n"
            "exposure_group: single\n"
            "arm_a_config: a\n"
            "arm_b_config: b\n"
            "switch_confirmed: yes\n"
            "evaluator_version: v\n"
            "contract_version: 1\n"
            "verdict: unverified\n"
            "verdict_reason: r\n"
            "side_effect: unmeasured\n"
            "side_effect_note: n\n"
            "crop_frame_offset: 0\n"
            "metrics:\n"
            "metric: m1 | sanitized label | role=target | direction=none | unit=sanitized unit | a=1 | b=2 | delta=1 | "
            "valid=true | reason=-\n"
            "metric: m2 | sanitized label 2 | role=side_effect | direction=none | unit=sanitized unit | a=n/a | "
            "b=n/a | delta=n/a | valid=false | reason=sanitized reason\n"
            "crops:\n";
        const char *csv =
            "module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason\n"
            "gamma,m1,\"label, \"\"quoted\"\"\nline two\r\nline three\",target,none,\"unit, with comma\",1,2,1,true,\n"
            "gamma,m2,\"second \"\"label\"\"\",side_effect,none,unit2,,,,false,\"reason, \"\"quoted\"\"\nsecond line\"\n";
        prepare_case("rfc4180_embedded");
        write_summary_text(summary);
        write_metrics_text(csv);
        CHECK(parse_current(&report, &err) == ISP_EVAL_OK);
        CHECK(report.metric_count == 2u);
        CHECK_STR_EQ(report.metrics[0].label, "label, \"quoted\"\nline two\r\nline three");
        CHECK_STR_EQ(report.metrics[0].unit, "unit, with comma");
        CHECK_STR_EQ(report.metrics[1].label, "second \"label\"");
        CHECK_STR_EQ(report.metrics[1].invalid_reason, "reason, \"quoted\"\nsecond line");
        CHECK(report.metrics[1].valid == false);
        cleanup_case();
    }

    /* Quoted empty numeric fields for an invalid metric are accepted. */
    {
        char *summary = build_simple_summary(
            "gamma",
            "metric: invalid_metric | label | role=side_effect | direction=higher_is_better | unit=count | a=n/a | "
            "b=n/a | delta=n/a | valid=false | reason=missing_roi:guard");
        char *csv = build_csv_with_rows(
            "gamma,invalid_metric,label,side_effect,higher_is_better,count,\"\",\"\",\"\",false,missing_roi:guard\n");
        prepare_case("quoted_empty_numeric");
        write_summary_text(summary);
        write_metrics_text(csv);
        CHECK(parse_current(&report, &err) == ISP_EVAL_OK);
        CHECK(report.metric_count == 1u);
        CHECK(report.metrics[0].valid == false);
        CHECK_STR_EQ(report.metrics[0].a_value, "");
        CHECK_STR_EQ(report.metrics[0].invalid_reason, "missing_roi:guard");
        cleanup_case();
        free(csv);
        free(summary);
    }

    /* Numeric precision variety preserved verbatim. */
    {
        char *summary = build_simple_summary(
            "gamma",
            "metric: a | l1 | role=target | direction=higher_is_better | unit=u | a=0 | b=-0 | delta=0 | valid=true | "
            "reason=-");
        char *s2 = build_simple_summary(
            "gamma",
            "metric: a | l1 | role=target | direction=higher_is_better | unit=u | a=0 | b=-0 | delta=0 | valid=true | "
            "reason=-\n"
            "metric: b | l2 | role=target | direction=lower_is_better | unit=u | a=1e+06 | b=1.23457e-05 | "
            "delta=-999999.999988 | valid=true | reason=-\n"
            "metric: c | l3 | role=target | direction=none | unit=u | a=1e+308 | b=-1e-308 | delta=-1e+308 | "
            "valid=true | reason=-");
        char *csv = build_csv_with_rows(
            "gamma,a,l1,target,higher_is_better,u,0,-0,0,true,\n"
            "gamma,b,l2,target,lower_is_better,u,1e+06,1.23457e-05,-999999.999988,true,\n"
            "gamma,c,l3,target,none,u,1e+308,-1e-308,-1e+308,true,\n");
        prepare_case("numeric_precision");
        write_summary_text(s2);
        write_metrics_text(csv);
        CHECK(parse_current(&report, &err) == ISP_EVAL_OK);
        CHECK(report.metric_count == 3u);
        CHECK_STR_EQ(report.metrics[0].a_value, "0");
        CHECK_STR_EQ(report.metrics[0].b_value, "-0");
        CHECK_STR_EQ(report.metrics[1].a_value, "1e+06");
        CHECK_STR_EQ(report.metrics[1].b_value, "1.23457e-05");
        CHECK_STR_EQ(report.metrics[2].a_value, "1e+308");
        CHECK_STR_EQ(report.metrics[2].b_value, "-1e-308");
        cleanup_case();
        free(csv);
        free(s2);
        free(summary);
    }

    /* CSV cross-check failures. */
    s = mutate(k_image_csv, "color_transform,target_metric", "ccm,target_metric");
    expect_status("module_mismatch", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv, "color_transform,target_metric,\"主目标指标, \"\"quoted\"\"\",target,lower_is_better",
               "color_transform,other_metric,\"主目标指标, \"\"quoted\"\"\",target,lower_is_better");
    expect_status("id_mismatch", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv, "color_transform,target_metric,\"主目标指标, \"\"quoted\"\"\",target,lower_is_better",
               "color_transform,target_metric,\"主目标指标, \"\"quoted\"\"\",side_effect,lower_is_better");
    expect_status("role_mismatch", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv, "color_transform,target_metric,\"主目标指标, \"\"quoted\"\"\",target,lower_is_better",
               "color_transform,target_metric,\"主目标指标, \"\"quoted\"\"\",target,higher_is_better");
    expect_status("direction_mismatch", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv, "code8,1.25,0.5,-0.75,true,", "code8,1.25,0.5,-0.75,false,");
    expect_status("valid_mismatch", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv, "code8,1.25,0.5,-0.75,true,", "code8,1.25,0.5,-0.76,true,");
    expect_status("numeric_mismatch", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv, "code8,1.25,0.5,-0.75,true,", "code8,1.25,0.5,-0.75,true,unexpected");
    expect_status("valid_metric_reason", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv, "code8,1.25,0.5,-0.75,true,", "code8,,0.5,-0.75,true,");
    expect_status("valid_metric_empty_number", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv, "code8,1.25,0.5,-0.75,true,", "code8,nan,0.5,-0.75,true,");
    expect_status("valid_metric_nan", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv, "code8,1.25,0.5,-0.75,true,", "code8,inf,0.5,-0.75,true,");
    expect_status("valid_metric_inf", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv, "code8,1.25,0.5,-0.75,true,", "code8,1e309,0.5,-0.75,true,");
    expect_status("valid_metric_overflow", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv, "code8,1.25,0.5,-0.75,true,", "code8,0x1p2,0.5,-0.75,true,");
    expect_status("valid_metric_hex", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv, "count,,,,false,missing_roi:guard", "count,0,0,0,false,missing_roi:guard");
    expect_status("invalid_metric_numbers", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv, "count,,,,false,missing_roi:guard", "count,,,,false,");
    expect_status("invalid_metric_no_reason", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    /* Header and syntax damage. */
    s = mutate(k_image_csv, "module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason",
               "module,metric_id,label,role,direction,unit,a_value,b_value,valid,delta,invalid_reason");
    expect_status("bad_header_order", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv, "invalid_reason\n", "invalid_reason,extra\n");
    expect_status("bad_header_extra", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv, "invalid_reason\n", "\"invalid_reason\"\n");
    expect_status("bad_header_quoted", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    {
        size_t clen = strlen(k_image_csv);
        char *bom = (char *)malloc(clen + 4u);
        memcpy(bom, "\xEF\xBB\xBF", 3u);
        memcpy(bom + 3u, k_image_csv, clen + 1u);
        expect_status("bad_header_bom", k_image_summary, bom, ISP_EVAL_ERR_FORMAT);
        free(bom);
    }

    s = mutate(k_image_csv, "invalid_reason\ncolor_transform,target_metric",
               "invalid_reason\r\ncolor_transform,target_metric");
    expect_status("bad_header_crlf", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv, ",\"主目标指标, \"\"quoted\"\"\",", ",\"主目标指标, \"\"quoted\"\",");
    expect_status("unterminated_quote", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv, ",\"主目标指标, \"\"quoted\"\"\",", ",主目标指标, \"quoted\",");
    expect_status("raw_quote_in_unquoted", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv, ",\"主目标指标, \"\"quoted\"\"\",", ",\"主目标指标, \"\"quoted\"\"\"x,");
    expect_status("char_after_quote", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv, "1.25,0.5,-0.75,true,\n", "1.25,0.5,-0.75,true\n");
    expect_status("too_few_fields", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv, "1.25,0.5,-0.75,true,\n", "1.25,0.5,-0.75,true,,\n");
    expect_status("too_many_fields", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv,
               "color_transform,precision_metric,精度指标,side_effect,none,code8,1.23457e-05,-2.5e+06,-2500000,true,\n",
               "\ncolor_transform,precision_metric,精度指标,side_effect,none,code8,1.23457e-05,-2.5e+06,-2500000,true,\n");
    expect_status("empty_csv_record", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv,
               "color_transform,precision_metric,精度指标,side_effect,none,code8,1.23457e-05,-2.5e+06,-2500000,true,\n",
               "color_transform,precision_metric,精度\"指标,side_effect,none,code8,1.23457e-05,-2.5e+06,-2500000,true,\n");
    expect_status("quote_in_unquoted_field", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv,
               "color_transform,precision_metric,精度指标,side_effect,none,code8,1.23457e-05,-2.5e+06,-2500000,true,\n",
               "color_transform,precision_metric,精度指标,side_effect,none,code8,1.23457e-05,-2.5e+06,-2500000,true,\r\n");
    expect_status("cr_outside_quote", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv,
               "color_transform,precision_metric,精度指标,side_effect,none,code8,1.23457e-05,-2.5e+06,-2500000,true,\n",
               "color_transform,precision_metric,精度指标,side_effect,none,code8,1.23457e-05,-2.5e+06,-2500000,true,,\n");
    expect_status("extra_row_fields", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    s = mutate(k_image_csv,
               "color_transform,precision_metric,精度指标,side_effect,none,code8,1.23457e-05,-2.5e+06,-2500000,true,\n",
               "");
    expect_status("missing_row", k_image_summary, s, ISP_EVAL_ERR_FORMAT);
    free(s);

    expect_status("header_only_with_metrics", k_image_summary,
                  "module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason\n",
                  ISP_EVAL_ERR_FORMAT);
    expect_status_raw("empty_csv", k_image_summary, strlen(k_image_summary), "", 0u, ISP_EVAL_ERR_FORMAT);

    /* Duplicate metric id in summary. */
    s = mutate(k_image_summary,
               "metric: precision_metric | 精度指标 | role=side_effect | direction=none | unit=code8 | "
               "a=1.23457e-05 | b=-2.5e+06 | delta=-2500000 | valid=true | reason=-\n",
               "metric: precision_metric | 精度指标 | role=side_effect | direction=none | unit=code8 | "
               "a=1.23457e-05 | b=-2.5e+06 | delta=-2500000 | valid=true | reason=-\n"
               "metric: precision_metric | 精度指标 | role=side_effect | direction=none | unit=code8 | "
               "a=1 | b=1 | delta=0 | valid=true | reason=-\n");
    expect_status("duplicate_metric_id", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);

    /* CSV label length boundary (95 bytes accepted, 96 rejected). */
    {
        char *label95 = repeat_char('L', 95u);
        char *label96 = repeat_char('L', 96u);
        const char *old_summary_line =
            "metric: precision_metric | 精度指标 | role=side_effect | direction=none | unit=code8 | "
            "a=1.23457e-05 | b=-2.5e+06 | delta=-2500000 | valid=true | reason=-\n";
        const char *old_row =
            "color_transform,precision_metric,精度指标,side_effect,none,code8,1.23457e-05,-2.5e+06,-2500000,true,\n";
        char new_summary_line[256];
        char *new_row95 = (char *)malloc(512u);
        char *new_row96 = (char *)malloc(512u);
        char *s2;
        char *c95;
        char *c96;

        snprintf(new_summary_line, sizeof(new_summary_line),
                 "metric: precision_metric | short | role=side_effect | direction=none | unit=code8 | "
                 "a=1.23457e-05 | b=-2.5e+06 | delta=-2500000 | valid=true | reason=-\n");
        snprintf(new_row95, 512u,
                 "color_transform,precision_metric,%s,side_effect,none,code8,1.23457e-05,-2.5e+06,-2500000,true,\n",
                 label95);
        snprintf(new_row96, 512u,
                 "color_transform,precision_metric,%s,side_effect,none,code8,1.23457e-05,-2.5e+06,-2500000,true,\n",
                 label96);
        s2 = mutate(k_image_summary, old_summary_line, new_summary_line);
        c95 = mutate(k_image_csv, old_row, new_row95);
        c96 = mutate(k_image_csv, old_row, new_row96);
        prepare_case("label_95");
        write_summary_text(s2);
        write_metrics_text(c95);
        CHECK(parse_current(&report, &err) == ISP_EVAL_OK);
        CHECK_STR_EQ(report.metrics[2].label, label95);
        cleanup_case();
        expect_status("label_96", s2, c96, ISP_EVAL_ERR_FORMAT);
        free(c96);
        free(c95);
        free(s2);
        free(new_row96);
        free(new_row95);
        free(label96);
        free(label95);
    }
}

/* ------------------------------------------------------------------------- */
/* UTF-8 and long text tests                                                 */
/* ------------------------------------------------------------------------- */

static void test_utf8_topic(void)
{
    isp_eval_html_report report;
    isp_eval_error err;
    char *label95;
    char *label96;
    char *summary;
    char *csv95;
    char *csv96;

    label95 = (char *)malloc(96u);
    label96 = (char *)malloc(97u);
    memset(label95, 0, 96u);
    memset(label96, 0, 97u);
    {
        size_t i;
        for (i = 0u; i + 3u <= 95u; i += 3u) {
            memcpy(label95 + i, "中", 3u);
        }
        while (i < 95u) {
            label95[i++] = 'x';
        }
        label95[95] = '\0';
        for (i = 0u; i + 3u <= 96u; i += 3u) {
            memcpy(label96 + i, "中", 3u);
        }
        while (i < 96u) {
            label96[i++] = 'x';
        }
        label96[96] = '\0';
    }
    summary = build_simple_summary(
        "gamma",
        "metric: m | summary_label | role=target | direction=none | unit=code8 | a=1 | b=2 | delta=1 | valid=true | "
        "reason=-");
    {
        char row95[512];
        char row96[512];
        snprintf(row95, sizeof(row95), "gamma,m,%s,target,none,code8,1,2,1,true,\n", label95);
        snprintf(row96, sizeof(row96), "gamma,m,%s,target,none,code8,1,2,1,true,\n", label96);
        csv95 = build_csv_with_rows(row95);
        csv96 = build_csv_with_rows(row96);
    }
    prepare_case("label_95_bytes");
    write_summary_text(summary);
    write_metrics_text(csv95);
    CHECK(parse_current(&report, &err) == ISP_EVAL_OK);
    CHECK(report.metric_count == 1u);
    CHECK(strlen(report.metrics[0].label) == 95u);
    CHECK(strstr(report.metrics[0].label, "中") != NULL);
    CHECK_STR_EQ(report.metrics[0].label, label95);
    cleanup_case();
    expect_status("label_96_bytes", summary, csv96, ISP_EVAL_ERR_FORMAT);
    free(csv96);
    free(csv95);
    free(summary);
    free(label96);
    free(label95);

    /* 255-byte UTF-8 invalid_reason accepted, 256 rejected. */
    {
        char *reason255 = (char *)malloc(256u);
        char *reason256 = (char *)malloc(257u);
        size_t pos = 0u;
        char metric255[2048];
        char metric256[2048];
        char row255[2048];
        char row256[2048];
        char *s255;
        char *s256;
        char *c255;
        char *c256;

        while (pos + 3u <= 255u) {
            memcpy(reason255 + pos, "错", 3u);
            pos += 3u;
        }
        while (pos < 255u) {
            reason255[pos++] = 'x';
        }
        reason255[255] = '\0';
        pos = 0u;
        while (pos + 3u <= 256u) {
            memcpy(reason256 + pos, "错", 3u);
            pos += 3u;
        }
        while (pos < 256u) {
            reason256[pos++] = 'x';
        }
        reason256[256] = '\0';
        snprintf(metric255, sizeof(metric255),
                 "metric: invalid_metric | 无效指标 | role=side_effect | direction=higher_is_better | unit=count | "
                 "a=n/a | b=n/a | delta=n/a | valid=false | reason=%s",
                 reason255);
        snprintf(metric256, sizeof(metric256),
                 "metric: invalid_metric | 无效指标 | role=side_effect | direction=higher_is_better | unit=count | "
                 "a=n/a | b=n/a | delta=n/a | valid=false | reason=%s",
                 reason256);
        snprintf(row255, sizeof(row255), "gamma,invalid_metric,label,side_effect,higher_is_better,count,,,,false,%s\n",
                 reason255);
        snprintf(row256, sizeof(row256), "gamma,invalid_metric,label,side_effect,higher_is_better,count,,,,false,%s\n",
                 reason256);
        s255 = build_simple_summary("gamma", metric255);
        s256 = build_simple_summary("gamma", metric256);
        c255 = build_csv_with_rows(row255);
        c256 = build_csv_with_rows(row256);
        prepare_case("reason_255_bytes");
        write_summary_text(s255);
        write_metrics_text(c255);
        CHECK(parse_current(&report, &err) == ISP_EVAL_OK);
        CHECK(report.metric_count == 1u);
        CHECK(strlen(report.metrics[0].invalid_reason) == 255u);
        CHECK(strstr(report.metrics[0].invalid_reason, "错") != NULL);
        CHECK_STR_EQ(report.metrics[0].invalid_reason, reason255);
        cleanup_case();
        expect_status("reason_256_bytes", s256, c256, ISP_EVAL_ERR_FORMAT);
        free(c256);
        free(c255);
        free(s256);
        free(s255);
        free(reason256);
        free(reason255);
    }
}

/* ------------------------------------------------------------------------- */
/* Negative and consistency tests                                            */
/* ------------------------------------------------------------------------- */

static void test_negative_topic(void)
{
    char *s;
    isp_eval_html_report report;
    isp_eval_error err;

    prepare_case("missing_summary");
    write_metrics_text(k_image_csv);
    CHECK(parse_current(&report, &err) == ISP_EVAL_ERR_MISSING_INPUT);
    CHECK(err.message[0] != '\0');
    cleanup_case();

    prepare_case("missing_metrics");
    write_summary_text(k_image_summary);
    CHECK(parse_current(&report, &err) == ISP_EVAL_ERR_MISSING_INPUT);
    CHECK(err.message[0] != '\0');
    cleanup_case();

    expect_status("both_missing", NULL, NULL, ISP_EVAL_ERR_MISSING_INPUT);
    expect_status("empty_summary", "", k_image_csv, ISP_EVAL_ERR_FORMAT);
    expect_status("empty_trace_summary", "", k_trace_csv, ISP_EVAL_ERR_FORMAT);

    /* NUL bytes and control characters. */
    {
        size_t len = strlen(k_image_summary);
        char *with_nul = (char *)malloc(len + 2u);
        memcpy(with_nul, k_image_summary, 20u);
        with_nul[20] = '\0';
        memcpy(with_nul + 21u, k_image_summary + 20u, len - 20u + 1u);
        expect_status_raw("nul_summary", with_nul, len + 1u, k_image_csv, strlen(k_image_csv), ISP_EVAL_ERR_FORMAT);
        free(with_nul);
    }
    {
        size_t len = strlen(k_image_csv);
        char *with_nul = (char *)malloc(len + 2u);
        memcpy(with_nul, k_image_csv, len + 1u);
        with_nul[len] = 'x';
        with_nul[len + 1u] = '\0';
        with_nul[len] = '\0';
        with_nul[len - 1u] = '\0';
        expect_status_raw("nul_csv", k_image_summary, strlen(k_image_summary), with_nul, len, ISP_EVAL_ERR_FORMAT);
        free(with_nul);
    }
    {
        size_t len = strlen(k_image_summary);
        char *bom = (char *)malloc(len + 4u);
        memcpy(bom, "\xEF\xBB\xBF", 3u);
        memcpy(bom + 3u, k_image_summary, len + 1u);
        expect_status("bom_summary", bom, k_image_csv, ISP_EVAL_ERR_FORMAT);
        free(bom);
    }
    s = mutate(k_image_summary, "case_id: unit_image_case\n", "case_id: unit_image_case\r\n");
    expect_status("cr_summary", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "case_id: unit_image_case\n", "case_id: unit_image_case\t\n");
    expect_status("tab_summary", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "case_id: unit_image_case\n", "case_id: bad\x01value\n");
    expect_status("control_summary", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);

    /* Key errors. */
    s = mutate(k_image_summary, "case_id: unit_image_case\n", "case_id: unit_image_case\ncase_id: dup\n");
    expect_status("duplicate_key", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "case_id: unit_image_case\n", "unknown_key: value\n");
    expect_status("unknown_key", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "scene: unit_scene_测试\n", "");
    expect_status("missing_key", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "metrics:\n", "");
    expect_status("missing_metrics_section", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "crops:\n", "");
    expect_status("missing_crops_section", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "metrics:\n", "metrics:\ncase_id: misplaced\n");
    expect_status("key_in_metrics_section", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "metrics:\n", "metrics:\ncrops:\nmetrics:\n");
    expect_status("duplicate_metrics_section", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "contract_version: 1\n", "contract_version: 2\n");
    expect_status("bad_contract_version", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "verdict: improved\n", "verdict: passed\n");
    expect_status("bad_verdict", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "side_effect: clean\n", "side_effect: ok\n");
    expect_status("bad_side_effect", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "switch_confirmed: yes\n", "switch_confirmed: true\n");
    expect_status("bad_switch", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "module: color_transform\n", "module: not_a_module\n");
    expect_status("bad_module", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "crop_frame_offset: 0\n", "crop_frame_offset: -1\n");
    expect_status("bad_crop_offset", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "crop_frame_offset: 0\n", "crop_frame_offset: 4294967296\n");
    expect_status("crop_offset_overflow", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "case_id: unit_image_case\n", "case_id: \n");
    expect_status("empty_case_id", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "case_id: unit_image_case\nmodule: color_transform\n",
               "meta: stray\ncase_id: unit_image_case\nmodule: color_transform\n");
    expect_status("prefixed_unknown_key", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);

    /* Ambiguous / unrecognized report kinds. */
    s = mutate(k_image_summary, "case_id: unit_image_case\n", "case_id: unit_image_case\ntrace_schema: 1\n");
    expect_status("ambiguous_kind", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    expect_status("unrecognized_kind", "module: color_transform\nscene: x\nmetrics:\n", k_image_csv,
                  ISP_EVAL_ERR_FORMAT);
    s = mutate(k_trace_summary, "metrics:\n", "crops:\nmetrics:\n");
    expect_status("trace_with_crops", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);

    /* Trace key/value errors. */
    s = mutate(k_trace_summary, "trace_schema: 1\n", "trace_schema: 2\n");
    expect_status("bad_trace_schema", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "time_basis: relative_ms\n", "time_basis: absolute_ms\n");
    expect_status("bad_time_basis", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "sync_tolerance_ms: 100\n", "sync_tolerance_ms: 4294967296\n");
    expect_status("bad_sync_tolerance", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "frame_count: 16\n", "frame_count: -1\n");
    expect_status("bad_frame_count", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "event_count: 2\n", "event_count: 2.5\n");
    expect_status("bad_event_count", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "reference_count: 2\n", "reference_count: 3\n");
    expect_status("reference_count_mismatch", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "reference_count: 2\n", "reference_count: abc\n");
    expect_status("bad_reference_count", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "log_format: valid\n", "log_format: passed\n");
    expect_status("bad_log_format", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "controlled_ab: improved\n", "controlled_ab: pass\n");
    expect_status("bad_controlled_ab", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "hardware_evidence: unverified\n", "hardware_evidence: verified\n");
    expect_status("bad_hardware_evidence", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "module: ae_control\n", "module: dummy_test\n");
    expect_status("bad_trace_module", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "provenance: synthetic_selfcheck\n", "provenance: \n");
    expect_status("empty_trace_provenance", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "log_format_reason: all_format_checks_passed\n", "log_format_reason: \n");
    expect_status("empty_log_format_reason", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "log_format_reason: all_format_checks_passed\n",
               "log_format_reason: all_format_checks_passed\nlog_format_reason: dup\n");
    expect_status("duplicate_trace_key", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "missing_fields: col_a;col_b\n", "");
    expect_status("missing_missing_fields_key", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "frame_reference_missing: -\n", "");
    expect_status("missing_frame_ref_key", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "references:\n", "");
    expect_status("missing_references_section", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "missing_fields: col_a;col_b\n", "missing_fields: \n");
    expect_status("empty_missing_fields", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);

    /* Reference line damage. */
    s = mutate(k_trace_summary, "reference: target_luma", "reference: bad name");
    expect_status("bad_ref_name", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "reference: aux_ref", "reference: bad..name");
    expect_status("bad_ref_name_dots", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "present=yes", "present=maybe");
    expect_status("bad_ref_present", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "valid=yes", "valid=perhaps");
    expect_status("bad_ref_valid", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "independent=yes", "independent=independent");
    expect_status("bad_ref_independent", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "value=128", "value=nan");
    expect_status("bad_ref_value_nan", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "value=128", "value=inf");
    expect_status("bad_ref_value_inf", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "value=128", "value=");
    expect_status("bad_ref_value_empty", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "time_ms=1000", "time_ms=-inf");
    expect_status("bad_ref_time_inf", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary, "source=synthetic_reference/ae_control/target_luma",
               "source=synthetic_reference/ae_control/target_luma | value=1");
    expect_status("bad_ref_marker", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary,
               "reference: aux_ref | kind=aux | present=no | valid=no | independent=unknown | source= | value=n/a | "
               "unit=- | time_ms=n/a | missing_reason=missing_reference:aux\n",
               "reference: target_luma | kind=aux | present=no | valid=no | independent=unknown | source= | value=n/a | "
               "unit=- | time_ms=n/a | missing_reason=missing_reference:aux\n");
    expect_status("duplicate_reference_name", s, k_trace_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_trace_summary,
               "references:\n"
               "reference: target_luma | kind=target_luma | present=yes | valid=yes | independent=yes | "
               "source=synthetic_reference/ae_control/target_luma | value=128 | unit=code8 | time_ms=1000 | "
               "missing_reason=-\n"
               "reference: aux_ref | kind=aux | present=no | valid=no | independent=unknown | source= | value=n/a | "
               "unit=- | time_ms=n/a | missing_reason=missing_reference:aux\n",
               "references:\n"
               "reference: (none)\n"
               "reference: aux_ref | kind=aux | present=no | valid=no | independent=unknown | source= | value=n/a | "
               "unit=- | time_ms=n/a | missing_reason=missing_reference:aux\n");
    {
        char *s2 = mutate(s, "reference_count: 2\n", "reference_count: 1\n");
        expect_status("ref_none_and_ref", s2, k_trace_csv, ISP_EVAL_ERR_FORMAT);
        free(s2);
    }
    free(s);
    s = mutate(k_trace_summary,
               "references:\n"
               "reference: target_luma | kind=target_luma | present=yes | valid=yes | independent=yes | "
               "source=synthetic_reference/ae_control/target_luma | value=128 | unit=code8 | time_ms=1000 | "
               "missing_reason=-\n"
               "reference: aux_ref | kind=aux | present=no | valid=no | independent=unknown | source= | value=n/a | "
               "unit=- | time_ms=n/a | missing_reason=missing_reference:aux\n",
               "references:\nreference: (none)\nreference: (none)\n");
    {
        char *s2 = mutate(s, "reference_count: 2\n", "reference_count: 0\n");
        expect_status("duplicate_none_sentinel", s2, k_trace_csv, ISP_EVAL_ERR_FORMAT);
        free(s2);
    }
    free(s);

    /* Image metric line damage. */
    s = mutate(k_image_summary, "role=target", "role=primary");
    expect_status("bad_summary_role", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "direction=lower_is_better", "direction=up");
    expect_status("bad_summary_direction", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "valid=true | reason=-", "valid=yes | reason=-");
    expect_status("bad_summary_valid", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary,
               "metric: invalid_metric | 无效指标 | role=side_effect | direction=higher_is_better | unit=count | "
               "a=n/a | b=n/a | delta=n/a | valid=false | reason=missing_roi:guard\n",
               "metric: invalid_metric | 无效指标 | role=side_effect | direction=higher_is_better | unit=count | "
               "a=0 | b=n/a | delta=n/a | valid=false | reason=missing_roi:guard\n");
    expect_status("invalid_summary_number", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "a=1.25 | b=0.5 | delta=-0.75", "a=n/a | b=n/a | delta=n/a");
    expect_status("valid_summary_na", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, " | unit=code8 | a=1.25", " a=1.25");
    expect_status("malformed_metric_line", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);

    /* Crop line / ROI / path safety. */
    s = mutate(k_image_summary,
               "crop: color_bars off=crops/color_bars_off.ppm on=crops/color_bars_on.ppm ab=crops/color_bars_ab.ppm "
               "diff=crops/color_bars_diff.ppm\n",
               "crop: color_bars off=crops/color_bars_off.ppm on=crops/color_bars_on.ppm ab=crops/color_bars_ab.ppm\n");
    expect_status("missing_crop_ref", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "off=crops/color_bars_off.ppm", "off=crops/../color_bars_off.ppm");
    expect_status("crop_traversal", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "off=crops/color_bars_off.ppm", "off=/crops/color_bars_off.ppm");
    expect_status("crop_absolute", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "off=crops/color_bars_off.ppm", "off=crops\\color_bars_off.ppm");
    expect_status("crop_backslash", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "off=crops/color_bars_off.ppm", "off=crops/sub/color_bars_off.ppm");
    expect_status("crop_extra_dir", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "off=crops/color_bars_off.ppm", "off=crops/other_off.ppm");
    expect_status("crop_wrong_roi_ref", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "off=crops/color_bars_off.ppm", "off=crops/color_bars_off.PPM");
    expect_status("crop_wrong_ext", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "crop: color_bars", "crop: bad.name");
    expect_status("crop_bad_roi", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary, "crop: color_bars", "crop: bad/name");
    expect_status("crop_bad_roi_slash", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary,
               "crop: color_bars off=crops/color_bars_off.ppm on=crops/color_bars_on.ppm ab=crops/color_bars_ab.ppm "
               "diff=crops/color_bars_diff.ppm\n",
               "crop: color_bars off=crops/color_bars_off.ppm on=crops/color_bars_on.ppm ab=crops/color_bars_ab.ppm "
               "diff=crops/color_bars_diff.ppm\n"
               "crop: color_bars off=crops/color_bars_off.ppm on=crops/color_bars_on.ppm ab=crops/color_bars_ab.ppm "
               "diff=crops/color_bars_diff.ppm\n");
    expect_status("duplicate_crop_roi", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
    s = mutate(k_image_summary,
               "crop_error: ab_mismatch: matrix bt709 != bt601\n",
               "crop_error: \n");
    expect_status("empty_crop_error", s, k_image_csv, ISP_EVAL_ERR_FORMAT);
    free(s);
}

/* ------------------------------------------------------------------------- */
/* Resource limit tests                                                      */
/* ------------------------------------------------------------------------- */

static void build_image_collection_case(unsigned metrics_count, unsigned crops_count, unsigned errors_count,
                                        char **out_s, char **out_c, size_t cap)
{
    char *summary = (char *)malloc(cap);
    char *csv = (char *)malloc(cap);
    size_t slen = 0u;
    size_t clen = 0u;
    unsigned i;

    if (summary == NULL || csv == NULL) {
        fprintf(stderr, "test setup error: out of memory\n");
        exit(2);
    }
    append_fmt(summary, cap, &slen,
               "case_id: limit_case\n"
               "module: gamma\n"
               "scene: limits\n"
               "provenance: synthetic_selfcheck\n"
               "data_note: note\n"
               "source_id: s\n"
               "source_frames: f\n"
               "exposure_group: single\n"
               "arm_a_config: a\n"
               "arm_b_config: b\n"
               "switch_confirmed: yes\n"
               "evaluator_version: v\n"
               "contract_version: 1\n"
               "verdict: unverified\n"
               "verdict_reason: r\n"
               "side_effect: unmeasured\n"
               "side_effect_note: n\n"
               "crop_frame_offset: 0\n"
               "metrics:\n");
    append_fmt(csv, cap, &clen,
               "module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason\n");
    for (i = 0u; i < metrics_count; ++i) {
        append_fmt(summary, cap, &slen,
                   "metric: m%02u | label%02u | role=target | direction=none | unit=code8 | a=1 | b=1 | delta=0 | "
                   "valid=true | reason=-\n",
                   i, i);
        append_fmt(csv, cap, &clen, "gamma,m%02u,label%02u,target,none,code8,1,1,0,true,\n", i, i);
    }
    append_fmt(summary, cap, &slen, "crops:\n");
    for (i = 0u; i < crops_count; ++i) {
        append_fmt(summary, cap, &slen,
                   "crop: roi%02u off=crops/roi%02u_off.ppm on=crops/roi%02u_on.ppm ab=crops/roi%02u_ab.ppm "
                   "diff=crops/roi%02u_diff.ppm\n",
                   i, i, i, i, i);
    }
    for (i = 0u; i < errors_count; ++i) {
        append_fmt(summary, cap, &slen, "crop_error: roiE%02u: failed\n", i);
    }
    *out_s = summary;
    *out_c = csv;
}

static void build_trace_references_case(unsigned ref_count, char **out_s, char **out_c)
{
    const size_t cap = 32768u;
    char *summary = (char *)malloc(cap);
    char *csv = (char *)malloc(cap);
    size_t slen = 0u;
    size_t clen = 0u;
    unsigned i;

    if (summary == NULL || csv == NULL) {
        fprintf(stderr, "test setup error: out of memory\n");
        exit(2);
    }
    append_fmt(summary, cap, &slen,
               "trace_schema: 1\n"
               "module: ae_control\n"
               "trace_id: ref_limits\n"
               "source: s\n"
               "device: d\n"
               "scene: sc\n"
               "provenance: synthetic_selfcheck\n"
               "data_note: note\n"
               "time_basis: relative_ms\n"
               "sync_tolerance_ms: 100\n"
               "frame_count: 1\n"
               "event_count: 1\n"
               "reference_count: %u\n"
               "log_format: valid\n"
               "log_format_reason: all_format_checks_passed\n"
               "controlled_ab: unverified\n"
               "controlled_ab_reason: r\n"
               "hardware_evidence: unverified\n"
               "hardware_evidence_reason: hw\n"
               "side_effect: unmeasured\n"
               "side_effect_note: nm\n"
               "references:\n",
               ref_count);
    for (i = 0u; i < ref_count; ++i) {
        append_fmt(summary, cap, &slen,
                   "reference: ref%02u | kind=target_luma | present=yes | valid=yes | independent=yes | source=s%02u | "
                   "value=1 | unit=code8 | time_ms=0 | missing_reason=-\n",
                   i, i);
    }
    append_fmt(summary, cap, &slen,
               "missing_fields: -\n"
               "frame_reference_missing: -\n"
               "metrics:\n"
               "metric: m | label | role=target | direction=none | unit=code8 | a=0 | b=0 | delta=0 | valid=true | "
               "reason=-\n");
    append_fmt(csv, cap, &clen,
               "module,metric_id,label,role,direction,unit,a_value,b_value,delta,valid,invalid_reason\n"
               "ae_control,m,label,target,none,code8,0,0,0,true,\n");
    *out_s = summary;
    *out_c = csv;
}

static void test_limits_topic(void)
{
    isp_eval_html_report report;
    isp_eval_error err;
    char *s;
    char *c;

    build_image_collection_case(16u, 16u, 17u, &s, &c, 65536u);
    prepare_case("collections_max");
    write_summary_text(s);
    write_metrics_text(c);
    CHECK(parse_current(&report, &err) == ISP_EVAL_OK);
    CHECK(report.metric_count == 16u);
    CHECK(report.crop_count == 16u);
    CHECK(report.crop_error_count == 17u);
    cleanup_case();
    free(s);
    free(c);

    build_image_collection_case(17u, 0u, 0u, &s, &c, 65536u);
    expect_status("metrics_17", s, c, ISP_EVAL_ERR_FORMAT);
    free(s);
    free(c);

    build_image_collection_case(1u, 17u, 0u, &s, &c, 65536u);
    expect_status("crops_17", s, c, ISP_EVAL_ERR_FORMAT);
    free(s);
    free(c);

    build_image_collection_case(1u, 0u, 18u, &s, &c, 65536u);
    expect_status("crop_errors_18", s, c, ISP_EVAL_ERR_FORMAT);
    free(s);
    free(c);

    build_trace_references_case(8u, &s, &c);
    prepare_case("refs_8");
    write_summary_text(s);
    write_metrics_text(c);
    CHECK(parse_current(&report, &err) == ISP_EVAL_OK);
    CHECK(report.reference_count == 8u);
    cleanup_case();
    free(s);
    free(c);

    build_trace_references_case(9u, &s, &c);
    expect_status("refs_9", s, c, ISP_EVAL_ERR_FORMAT);
    free(s);
    free(c);

    /* Input size boundaries. */
    {
        const size_t max_bytes = (size_t)ISP_EVAL_HTML_MAX_SUMMARY_BYTES;
        size_t base_len = strlen(k_image_summary);
        size_t note_prefix = strlen("note: ");
        size_t pad = max_bytes - base_len - note_prefix - 1u;
        char *buf = (char *)malloc(max_bytes + 2u);

        if (buf == NULL) {
            fprintf(stderr, "test setup error: out of memory\n");
            exit(2);
        }
        memcpy(buf, k_image_summary, base_len);
        memcpy(buf + base_len, "note: ", note_prefix);
        memset(buf + base_len + note_prefix, 'a', pad);
        buf[max_bytes - 1u] = '\n';
        CHECK(base_len + note_prefix + pad + 1u == max_bytes);

        prepare_case("summary_exact_max");
        write_leaf_bytes("summary.txt", buf, max_bytes);
        write_metrics_text(k_image_csv);
        CHECK(parse_current(&report, &err) == ISP_EVAL_OK);
        CHECK(report.metric_count == 3u);
        cleanup_case();
        free(buf);
    }
    {
        const size_t max_bytes = (size_t)ISP_EVAL_HTML_MAX_SUMMARY_BYTES;
        size_t base_len = strlen(k_image_summary);
        size_t note_prefix = strlen("note: ");
        size_t pad = max_bytes + 1u - base_len - note_prefix - 1u;
        char *buf = (char *)malloc(max_bytes + 2u);

        if (buf == NULL) {
            fprintf(stderr, "test setup error: out of memory\n");
            exit(2);
        }
        memcpy(buf, k_image_summary, base_len);
        memcpy(buf + base_len, "note: ", note_prefix);
        memset(buf + base_len + note_prefix, 'a', pad);
        buf[max_bytes] = '\n';
        expect_status_raw("summary_over_max", buf, max_bytes + 1u, k_image_csv, strlen(k_image_csv),
                          ISP_EVAL_ERR_FORMAT);
        free(buf);
    }
    {
        const size_t max_bytes = (size_t)ISP_EVAL_HTML_MAX_METRICS_CSV_BYTES;
        char *buf = (char *)malloc(max_bytes + 1u);
        if (buf == NULL) {
            fprintf(stderr, "test setup error: out of memory\n");
            exit(2);
        }
        memset(buf, 'a', max_bytes);
        buf[max_bytes] = '\0';
        expect_status_raw("metrics_over_max", k_image_summary, strlen(k_image_summary), buf, max_bytes + 1u,
                          ISP_EVAL_ERR_FORMAT);
        free(buf);
    }

    /* Long header fields at max and max+1. */
    {
        char *v255 = repeat_char('c', 255u);
        char *v256 = repeat_char('c', 256u);
        char *s255 = replace_top_line(k_image_summary, "arm_a_config", v255);
        char *s256 = replace_top_line(k_image_summary, "arm_a_config", v256);
        expect_status("arm_a_config_255", s255, k_image_csv, ISP_EVAL_OK);
        expect_status("arm_a_config_256", s256, k_image_csv, ISP_EVAL_ERR_FORMAT);
        free(s256);
        free(s255);
        free(v256);
        free(v255);
    }
    {
        char *v511 = repeat_char('n', 511u);
        char *v512 = repeat_char('n', 512u);
        char *s511 = replace_top_line(k_image_summary, "data_note", v511);
        char *s512 = replace_top_line(k_image_summary, "data_note", v512);
        expect_status("data_note_511", s511, k_image_csv, ISP_EVAL_OK);
        expect_status("data_note_512", s512, k_image_csv, ISP_EVAL_ERR_FORMAT);
        free(s512);
        free(s511);
        free(v512);
        free(v511);
    }
    {
        char *v255 = repeat_char('r', 255u);
        char *v256 = repeat_char('r', 256u);
        char *s255 = replace_top_line(k_image_summary, "verdict_reason", v255);
        char *s256 = replace_top_line(k_image_summary, "verdict_reason", v256);
        expect_status("verdict_reason_255", s255, k_image_csv, ISP_EVAL_OK);
        expect_status("verdict_reason_256", s256, k_image_csv, ISP_EVAL_ERR_FORMAT);
        free(s256);
        free(s255);
        free(v256);
        free(v255);
    }
    {
        char *v1023 = repeat_char('m', 1023u);
        char *v1024 = repeat_char('m', 1024u);
        char *s1023 = replace_top_line(k_trace_summary, "missing_fields", v1023);
        char *s1024 = replace_top_line(k_trace_summary, "missing_fields", v1024);
        expect_status("missing_fields_1023", s1023, k_trace_csv, ISP_EVAL_OK);
        expect_status("missing_fields_1024", s1024, k_trace_csv, ISP_EVAL_ERR_FORMAT);
        free(s1024);
        free(s1023);
        free(v1024);
        free(v1023);
    }
    {
        char *v1023 = repeat_char('s', 1023u);
        char *v1024 = repeat_char('s', 1024u);
        char *l1023 = (char *)malloc(2048u);
        char *l1024 = (char *)malloc(2048u);
        char *s1023;
        char *s1024;
        snprintf(l1023, 2048u, "source=%s", v1023);
        snprintf(l1024, 2048u, "source=%s", v1024);
        s1023 = mutate(k_trace_summary, "source=synthetic_reference/ae_control/target_luma", l1023);
        s1024 = mutate(k_trace_summary, "source=synthetic_reference/ae_control/target_luma", l1024);
        expect_status("ref_source_1023", s1023, k_trace_csv, ISP_EVAL_OK);
        expect_status("ref_source_1024", s1024, k_trace_csv, ISP_EVAL_ERR_FORMAT);
        free(s1024);
        free(s1023);
        free(l1024);
        free(l1023);
        free(v1024);
        free(v1023);
    }
    {
        char *num47 = repeat_char('0', 47u);
        char *num48 = repeat_char('0', 48u);
        char smetric47[512];
        char smetric48[512];
        char row47[512];
        char row48[512];
        char *s47;
        char *s48;
        char *c47;
        char *c48;
        const char *old_metric =
            "metric: precision_metric | 精度指标 | role=side_effect | direction=none | unit=code8 | "
            "a=1.23457e-05 | b=-2.5e+06 | delta=-2500000 | valid=true | reason=-\n";
        const char *old_row =
            "color_transform,precision_metric,精度指标,side_effect,none,code8,1.23457e-05,-2.5e+06,-2500000,true,\n";
        num47[0] = '1';
        num47[1] = '.';
        num48[0] = '1';
        num48[1] = '.';
        snprintf(smetric47, sizeof(smetric47),
                 "metric: precision_metric | 精度指标 | role=side_effect | direction=none | unit=code8 | "
                 "a=%s | b=%s | delta=%s | valid=true | reason=-\n",
                 num47, num47, num47);
        snprintf(smetric48, sizeof(smetric48),
                 "metric: precision_metric | 精度指标 | role=side_effect | direction=none | unit=code8 | "
                 "a=%s | b=%s | delta=%s | valid=true | reason=-\n",
                 num48, num48, num48);
        snprintf(row47, sizeof(row47), "color_transform,precision_metric,精度指标,side_effect,none,code8,%s,%s,%s,true,\n",
                 num47, num47, num47);
        snprintf(row48, sizeof(row48), "color_transform,precision_metric,精度指标,side_effect,none,code8,%s,%s,%s,true,\n",
                 num48, num48, num48);
        s47 = mutate(k_image_summary, old_metric, smetric47);
        s48 = mutate(k_image_summary, old_metric, smetric48);
        c47 = mutate(k_image_csv, old_row, row47);
        c48 = mutate(k_image_csv, old_row, row48);
        prepare_case("numeric_47");
        write_summary_text(s47);
        write_metrics_text(c47);
        CHECK(parse_current(&report, &err) == ISP_EVAL_OK);
        CHECK_STR_EQ(report.metrics[2].a_value, num47);
        cleanup_case();
        expect_status("numeric_48", s48, c48, ISP_EVAL_ERR_FORMAT);
        free(c48);
        free(c47);
        free(s48);
        free(s47);
        free(num48);
        free(num47);
    }
}

/* ------------------------------------------------------------------------- */
/* Error mapping / path / read-boundary tests                                */
/* ------------------------------------------------------------------------- */

static void test_errors_topic(void)
{
    isp_eval_html_report report;
    isp_eval_error err;
    isp_eval_status status;
    char path[800];

    isp_eval_html_report_init(&report);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_parse_directory(NULL, &report, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(err.message[0] != '\0');
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_parse_directory("", &report, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_html_parse_directory(g_case_dir, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);

    {
        char missing_dir[800];
        snprintf(missing_dir, sizeof(missing_dir), "%s/does_not_exist_hp", ISP_EVAL_HTML_PARSE_TEST_BINDIR);
        isp_eval_html_report_init(&report);
        CHECK(isp_eval_html_parse_directory(missing_dir, &report, NULL) == ISP_EVAL_ERR_MISSING_INPUT);
        CHECK(report.kind == ISP_EVAL_HTML_KIND_UNKNOWN);
    }

    prepare_case("summary_is_dir");
    path_at(path, sizeof(path), "summary.txt");
    (void)make_dir(path);
    write_metrics_text(k_image_csv);
    CHECK(parse_current(&report, &err) == ISP_EVAL_ERR_IO);
    CHECK(err.message[0] != '\0');
    cleanup_case();

    prepare_case("metrics_is_dir");
    path_at(path, sizeof(path), "metrics.csv");
    (void)make_dir(path);
    write_summary_text(k_image_summary);
    CHECK(parse_current(&report, &err) == ISP_EVAL_ERR_IO);
    CHECK(err.message[0] != '\0');
    cleanup_case();

    prepare_case("trailing_slash");
    write_summary_text(k_image_summary);
    write_metrics_text(k_image_csv);
    {
        char dir_slash[800];
        size_t len = strlen(g_case_dir);
        memcpy(dir_slash, g_case_dir, len);
        dir_slash[len] = '/';
        dir_slash[len + 1u] = '\0';
        isp_eval_html_report_init(&report);
        isp_eval_error_clear(&err);
        status = isp_eval_html_parse_directory(dir_slash, &report, &err);
        CHECK(status == ISP_EVAL_OK);
    }
    cleanup_case();

    /* Parser must not read crops/, manifest or any other file. */
    prepare_case("only_two_files");
    write_summary_text(k_image_summary);
    write_metrics_text(k_image_csv);
    write_leaf_bytes("manifest.ini", "[manifest]\nschema = 999\nbad", 31u);
    write_leaf_bytes("crops", "not a directory and not a ppm", 29u);
    CHECK(parse_current(&report, &err) == ISP_EVAL_OK);
    cleanup_extra("manifest.ini");
    cleanup_extra("crops");
    cleanup_case();

    /* Reference numeric formats accepted. */
    {
        char *s = mutate(k_trace_summary, "value=128", "value=1.5e-3");
        expect_status("ref_value_precision", s, k_trace_csv, ISP_EVAL_OK);
        free(s);
        s = mutate(k_trace_summary, "time_ms=1000", "time_ms=n/a");
        expect_status("ref_time_na", s, k_trace_csv, ISP_EVAL_OK);
        free(s);
    }
}

/* ------------------------------------------------------------------------- */
/* Manual real-CLI sample validation mode                                     */
/* ------------------------------------------------------------------------- */

static int validate_dirs(int argc, char **argv)
{
    int i;
    int failures = 0;
    int success = 0;

    for (i = 2; i < argc; ++i) {
        isp_eval_html_report report;
        isp_eval_error err;
        isp_eval_status status;

        isp_eval_html_report_init(&report);
        isp_eval_error_clear(&err);
        status = isp_eval_html_parse_directory(argv[i], &report, &err);
        if (status != ISP_EVAL_OK) {
            ++failures;
            fprintf(stderr, "FAIL %s: status=%d %s\n", argv[i], (int)status, err.message);
        } else {
            ++success;
            printf("OK %s kind=%s module=%s metrics=%lu crops=%lu crop_errors=%lu references=%lu\n", argv[i],
                   report.kind == ISP_EVAL_HTML_KIND_IMAGE_RUN ? "image" : "trace", report.module,
                   (unsigned long)report.metric_count, (unsigned long)report.crop_count,
                   (unsigned long)report.crop_error_count, (unsigned long)report.reference_count);
        }
    }
    printf("validated=%d failures=%d\n", success + failures, failures);
    return failures == 0 ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: %s <topic> | --validate-dir <report-dir>...\n", argv[0]);
        return 2;
    }
    if (strcmp(argv[1], "--validate-dir") == 0) {
        return validate_dirs(argc, argv);
    }
    g_topic = argv[1];
    if (strcmp(g_topic, "image") == 0) {
        test_image_topic();
    } else if (strcmp(g_topic, "trace") == 0) {
        test_trace_topic();
    } else if (strcmp(g_topic, "csv") == 0) {
        test_csv_topic();
    } else if (strcmp(g_topic, "utf8") == 0) {
        test_utf8_topic();
    } else if (strcmp(g_topic, "negative") == 0) {
        test_negative_topic();
    } else if (strcmp(g_topic, "limits") == 0) {
        test_limits_topic();
    } else if (strcmp(g_topic, "errors") == 0) {
        test_errors_topic();
    } else {
        fprintf(stderr, "unknown topic '%s'\n", g_topic);
        return 2;
    }
    printf("%s: %d checks, %d failures\n", g_topic, g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
