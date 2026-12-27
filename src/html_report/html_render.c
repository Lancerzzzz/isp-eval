/*
 * v0.6 offline visual report presentation layer.
 *
 * Renders an in-memory isp_eval_html_report (+ optional embedded crop images)
 * into a deterministic single-file HTML document:
 *   - inline CSS only, no JavaScript, no external links/URLs, CSP meta;
 *   - every report/image text field is bounded, UTF-8-repaired and
 *     HTML-escaped; image data URIs are whitelisted to data:image/<fmt>;base64;
 *   - resource limits are enforced on output size and embedded image bytes;
 *   - isp_eval_html_write_file() refuses to overwrite existing files and
 *     removes partial output on any failure.
 *
 * Pure C11 + standard C library; reads no files (write_file only opens the
 * new output path for writing).
 */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include "isp_eval/html_report.h"

#include "html_internal.h"

#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <sys/stat.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#endif

/* ------------------------------------------------------------------------- */
/* Output sink with hard byte limit                                          */
/* ------------------------------------------------------------------------- */

typedef struct html_sink {
    bool to_file;
    FILE *fp;
    char *mem;
    size_t len;
    size_t cap;
    size_t limit;
    bool failed;
    bool limit_hit;
    bool oom;
    isp_eval_status error_status;
    char error_message[ISP_EVAL_REASON_MAX];
} html_sink;

static void sink_fail(html_sink *sink, isp_eval_status status, const char *message)
{
    if (sink == NULL || sink->failed) {
        return;
    }
    sink->failed = true;
    sink->error_status = status;
    if (status == ISP_EVAL_ERR_UNSUPPORTED) {
        sink->limit_hit = true;
    } else if (status == ISP_EVAL_ERR_NO_MEMORY) {
        sink->oom = true;
    }
    if (message != NULL && message[0] != '\0') {
        (void)snprintf(sink->error_message, sizeof(sink->error_message), "%s", message);
        sink->error_message[sizeof(sink->error_message) - 1] = '\0';
    }
}

static void sink_init_mem(html_sink *sink, size_t limit)
{
    memset(sink, 0, sizeof(*sink));
    sink->to_file = false;
    sink->limit = limit;
}

static void sink_init_file(html_sink *sink, FILE *fp, size_t limit)
{
    memset(sink, 0, sizeof(*sink));
    sink->to_file = true;
    sink->fp = fp;
    sink->limit = limit;
}

static bool sink_reserve_mem(html_sink *sink, size_t need_with_nul)
{
    size_t new_cap;
    size_t max_cap;
    char *grown;

    if (need_with_nul <= sink->cap) {
        return true;
    }
    max_cap = sink->limit < (size_t)-2 ? sink->limit + 1u : sink->limit;
    if (need_with_nul > max_cap) {
        sink_fail(sink, ISP_EVAL_ERR_UNSUPPORTED, "HTML output exceeds maximum allowed size");
        return false;
    }
    new_cap = sink->cap == 0u ? 4096u : sink->cap;
    while (new_cap < need_with_nul) {
        if (new_cap > max_cap / 2u) {
            new_cap = max_cap;
            break;
        }
        new_cap *= 2u;
    }
    if (new_cap < need_with_nul) {
        new_cap = need_with_nul;
    }
    grown = (char *)realloc(sink->mem, new_cap);
    if (grown == NULL) {
        sink_fail(sink, ISP_EVAL_ERR_NO_MEMORY, "out of memory rendering HTML");
        return false;
    }
    sink->mem = grown;
    sink->cap = new_cap;
    return true;
}

static bool sink_write(html_sink *sink, const char *data, size_t n)
{
    if (sink == NULL || sink->failed) {
        return false;
    }
    if (n == 0u) {
        return true;
    }
    if (data == NULL) {
        sink_fail(sink, ISP_EVAL_ERR_INTERNAL, "internal error: null HTML fragment");
        return false;
    }
    if (sink->len > sink->limit || n > sink->limit - sink->len) {
        sink_fail(sink, ISP_EVAL_ERR_UNSUPPORTED, "HTML output exceeds maximum allowed size");
        return false;
    }
    if (sink->to_file) {
        if (fwrite(data, 1u, n, sink->fp) != n) {
            sink_fail(sink, ISP_EVAL_ERR_IO, "cannot write HTML output file");
            return false;
        }
    } else {
        if (!sink_reserve_mem(sink, sink->len + n + 1u)) {
            return false;
        }
        memcpy(sink->mem + sink->len, data, n);
    }
    sink->len += n;
    if (!sink->to_file) {
        sink->mem[sink->len] = '\0';
    }
    return true;
}

static bool sink_lit(html_sink *sink, const char *text)
{
    return sink_write(sink, text, strlen(text));
}

static bool sink_uint(html_sink *sink, unsigned long value)
{
    char buf[32];
    int written = snprintf(buf, sizeof(buf), "%lu", value);

    if (written < 0 || (size_t)written >= sizeof(buf)) {
        sink_fail(sink, ISP_EVAL_ERR_INTERNAL, "internal formatting error");
        return false;
    }
    return sink_write(sink, buf, (size_t)written);
}

/* ------------------------------------------------------------------------- */
/* Safe fixed-buffer text and HTML/UTF-8 escaping                            */
/* ------------------------------------------------------------------------- */

static size_t bounded_len(const char *text, size_t cap)
{
    const char *nul;

    if (text == NULL || cap == 0u) {
        return 0u;
    }
    nul = (const char *)memchr(text, '\0', cap);
    return nul != NULL ? (size_t)(nul - text) : cap;
}

static bool fixed_eq(const char *text, size_t cap, const char *literal)
{
    size_t len = bounded_len(text, cap);
    size_t lit_len = strlen(literal);

    return len == lit_len && (len == 0u || memcmp(text, literal, len) == 0);
}

/*
 * Validate one UTF-8 sequence at s[0..n). Returns its byte length or 0 when
 * invalid (overlong, surrogate, out of range, truncated, stray continuation).
 */
static size_t utf8_seq_len(const unsigned char *s, size_t n)
{
    unsigned char c = s[0];

    if (c < 0x80u) {
        return 1u;
    }
    if (c >= 0xC2u && c <= 0xDFu) {
        return (n >= 2u && (s[1] & 0xC0u) == 0x80u) ? 2u : 0u;
    }
    if (c == 0xE0u) {
        return (n >= 3u && s[1] >= 0xA0u && s[1] <= 0xBFu && (s[2] & 0xC0u) == 0x80u) ? 3u : 0u;
    }
    if ((c >= 0xE1u && c <= 0xECu) || (c >= 0xEEu && c <= 0xEFu)) {
        return (n >= 3u && (s[1] & 0xC0u) == 0x80u && (s[2] & 0xC0u) == 0x80u) ? 3u : 0u;
    }
    if (c == 0xEDu) {
        return (n >= 3u && s[1] >= 0x80u && s[1] <= 0x9Fu && (s[2] & 0xC0u) == 0x80u) ? 3u : 0u;
    }
    if (c == 0xF0u) {
        return (n >= 4u && s[1] >= 0x90u && s[1] <= 0xBFu && (s[2] & 0xC0u) == 0x80u &&
                (s[3] & 0xC0u) == 0x80u)
                   ? 4u
                   : 0u;
    }
    if (c >= 0xF1u && c <= 0xF3u) {
        return (n >= 4u && (s[1] & 0xC0u) == 0x80u && (s[2] & 0xC0u) == 0x80u &&
                (s[3] & 0xC0u) == 0x80u)
                   ? 4u
                   : 0u;
    }
    if (c == 0xF4u) {
        return (n >= 4u && s[1] >= 0x80u && s[1] <= 0x8Fu && (s[2] & 0xC0u) == 0x80u &&
                (s[3] & 0xC0u) == 0x80u)
                   ? 4u
                   : 0u;
    }
    return 0u;
}

/* Escape text with explicit byte length; strips controls, repairs UTF-8. */
static bool sink_escape_len(html_sink *sink, const char *text, size_t len)
{
    size_t i = 0;

    if (text == NULL || len == 0u) {
        return !sink->failed;
    }
    while (i < len && !sink->failed) {
        unsigned char c = (unsigned char)text[i];
        if (c >= 0x80u) {
            size_t seq = utf8_seq_len((const unsigned char *)text + i, len - i);
            if (seq == 0u) {
                sink_write(sink, "\xEF\xBF\xBD", 3u); /* U+FFFD */
                ++i;
                continue;
            }
            if (seq == 2u) {
                unsigned int cp = ((unsigned int)(c & 0x1Fu) << 6) | (unsigned int)((unsigned char)text[i + 1] & 0x3Fu);
                if (cp >= 0x80u && cp <= 0x9Fu) {
                    sink_write(sink, " ", 1u); /* C1 control -> space */
                } else {
                    sink_write(sink, text + i, seq);
                }
            } else {
                sink_write(sink, text + i, seq);
            }
            i += seq;
            continue;
        }
        if (c < 0x20u || c == 0x7Fu) {
            sink_write(sink, " ", 1u);
        } else if (c == '&') {
            sink_write(sink, "&amp;", 5u);
        } else if (c == '<') {
            sink_write(sink, "&lt;", 4u);
        } else if (c == '>') {
            sink_write(sink, "&gt;", 4u);
        } else if (c == '"') {
            sink_write(sink, "&quot;", 6u);
        } else if (c == '\'') {
            sink_write(sink, "&#39;", 5u);
        } else {
            sink_write(sink, text + i, 1u);
        }
        ++i;
    }
    return !sink->failed;
}

static bool sink_esc(html_sink *sink, const char *text, size_t cap)
{
    return sink_escape_len(sink, text, bounded_len(text, cap));
}

static bool sink_esc_or_dash(html_sink *sink, const char *text, size_t cap)
{
    size_t len = bounded_len(text, cap);

    if (len == 0u) {
        return sink_lit(sink, "<span class=\"muted\">—</span>");
    }
    return sink_escape_len(sink, text, len);
}

/* ------------------------------------------------------------------------- */
/* Status names and Chinese presentation mapping                             */
/* ------------------------------------------------------------------------- */

static const char *verdict_zh(const char *value, size_t cap)
{
    if (fixed_eq(value, cap, "improved")) {
        return "改善";
    }
    if (fixed_eq(value, cap, "improved_with_cost")) {
        return "有代价改善";
    }
    if (fixed_eq(value, cap, "no_significant_change")) {
        return "无显著变化";
    }
    if (fixed_eq(value, cap, "worse")) {
        return "变差";
    }
    if (fixed_eq(value, cap, "unverified")) {
        return "未验证";
    }
    return "未知状态";
}

static const char *verdict_class(const char *value, size_t cap)
{
    if (fixed_eq(value, cap, "improved")) {
        return "st-good";
    }
    if (fixed_eq(value, cap, "improved_with_cost")) {
        return "st-warn";
    }
    if (fixed_eq(value, cap, "no_significant_change")) {
        return "st-neutral";
    }
    if (fixed_eq(value, cap, "worse")) {
        return "st-bad";
    }
    return "st-unknown";
}

static const char *log_format_zh(const char *value, size_t cap)
{
    if (fixed_eq(value, cap, "valid")) {
        return "有效";
    }
    if (fixed_eq(value, cap, "invalid")) {
        return "无效";
    }
    if (fixed_eq(value, cap, "unverified")) {
        return "未验证";
    }
    return "未知状态";
}

static const char *log_format_class(const char *value, size_t cap)
{
    if (fixed_eq(value, cap, "valid")) {
        return "st-good";
    }
    if (fixed_eq(value, cap, "invalid")) {
        return "st-bad";
    }
    return "st-unknown";
}

static const char *controlled_zh(const char *value, size_t cap)
{
    if (fixed_eq(value, cap, "improved")) {
        return "改善";
    }
    if (fixed_eq(value, cap, "no_significant_change")) {
        return "无显著变化";
    }
    if (fixed_eq(value, cap, "worse")) {
        return "变差";
    }
    if (fixed_eq(value, cap, "unverified")) {
        return "未验证";
    }
    return "未知状态";
}

static const char *controlled_class(const char *value, size_t cap)
{
    if (fixed_eq(value, cap, "improved")) {
        return "st-good";
    }
    if (fixed_eq(value, cap, "no_significant_change")) {
        return "st-neutral";
    }
    if (fixed_eq(value, cap, "worse")) {
        return "st-bad";
    }
    return "st-unknown";
}

static const char *hardware_zh(const char *value, size_t cap)
{
    if (fixed_eq(value, cap, "confirmed")) {
        return "日志证据一致";
    }
    if (fixed_eq(value, cap, "not_confirmed")) {
        return "未确认";
    }
    if (fixed_eq(value, cap, "contradicted")) {
        return "存在矛盾";
    }
    if (fixed_eq(value, cap, "unverified")) {
        return "未验证";
    }
    return "未知状态";
}

static const char *hardware_class(const char *value, size_t cap)
{
    if (fixed_eq(value, cap, "confirmed")) {
        return "st-info";
    }
    if (fixed_eq(value, cap, "not_confirmed") || fixed_eq(value, cap, "contradicted")) {
        return "st-bad";
    }
    return "st-unknown";
}

static const char *side_effect_zh(const char *value, size_t cap)
{
    if (fixed_eq(value, cap, "clean")) {
        return "无代价（已测）";
    }
    if (fixed_eq(value, cap, "cost")) {
        return "有代价";
    }
    if (fixed_eq(value, cap, "unmeasured")) {
        return "未测量";
    }
    return "未知状态";
}

static const char *side_effect_class(const char *value, size_t cap)
{
    if (fixed_eq(value, cap, "clean")) {
        return "st-good";
    }
    if (fixed_eq(value, cap, "cost")) {
        return "st-bad";
    }
    return "st-unknown";
}

static bool is_chart_report(const isp_eval_html_report *report)
{
    return report->kind == ISP_EVAL_HTML_KIND_IMAGE_RUN &&
           fixed_eq(report->module, sizeof(report->module), "false_color_chart");
}

static bool is_multiframe_nr_report(const isp_eval_html_report *report)
{
    return report->kind == ISP_EVAL_HTML_KIND_IMAGE_RUN &&
           (fixed_eq(report->module, sizeof(report->module), "luma_nr_multiframe") ||
            fixed_eq(report->module, sizeof(report->module), "chroma_nr_multiframe"));
}

static const char *report_side_effect_zh(const isp_eval_html_report *report)
{
    if (fixed_eq(report->side_effect, sizeof(report->side_effect), "clean") &&
        (is_chart_report(report) || is_multiframe_nr_report(report))) {
        return "已测保护区未见超限损害";
    }
    return side_effect_zh(report->side_effect, sizeof(report->side_effect));
}

static const char *role_zh(const char *value, size_t cap)
{
    if (fixed_eq(value, cap, "target")) {
        return "目标";
    }
    if (fixed_eq(value, cap, "side_effect")) {
        return "副作用/代价";
    }
    return "其他";
}

static const char *direction_zh(const char *value, size_t cap)
{
    if (fixed_eq(value, cap, "higher_is_better")) {
        return "越高越好";
    }
    if (fixed_eq(value, cap, "lower_is_better")) {
        return "越低越好";
    }
    if (fixed_eq(value, cap, "none")) {
        return "仅信息（不定方向）";
    }
    return "未知方向";
}

static bool role_is(const isp_eval_html_metric *metric, const char *role)
{
    return fixed_eq(metric->role, sizeof(metric->role), role);
}

static const char *provenance_label(const isp_eval_html_report *report, const char **css_class)
{
    if (fixed_eq(report->provenance, sizeof(report->provenance), "synthetic_selfcheck")) {
        *css_class = "badge badge-synth";
        return "合成自检 synthetic_selfcheck";
    }
    if (fixed_eq(report->provenance, sizeof(report->provenance), "real_device")) {
        *css_class = "badge badge-real";
        return "来源声明 real_device（未核验）";
    }
    if (fixed_eq(report->provenance, sizeof(report->provenance), "device_record")) {
        *css_class = "badge badge-real";
        return "来源声明 device_record（未核验）";
    }
    *css_class = "badge";
    return "来源声明未验证";
}

static void sink_pill(html_sink *sink, const char *css_class, const char *zh, const char *value, size_t cap)
{
    sink_lit(sink, "<span class=\"pill ");
    sink_lit(sink, css_class);
    sink_lit(sink, "\">");
    sink_lit(sink, zh);
    sink_lit(sink, "（");
    sink_esc(sink, value, cap);
    sink_lit(sink, "）</span>");
}

static void sink_provenance_banner(html_sink *sink, const isp_eval_html_report *report)
{
    if (fixed_eq(report->provenance, sizeof(report->provenance), "synthetic_selfcheck")) {
        sink_lit(sink, "<div class=\"banner synth\"><b>合成自检（synthetic_selfcheck）</b>：本报告来自合成自检样本，"
                       "仅用于验证格式、解析与报告链路，不代表真机 ISP 效果、画质达标或硬件验收；"
                       "硬件证据不可据此视为已核实。</div>");
    } else if (fixed_eq(report->provenance, sizeof(report->provenance), "real_device")) {
        sink_lit(sink, "<div class=\"banner\"><b>来源声明 real_device（工具不核验来源）</b>：仅输出域文件级 A/B 比较，"
                       "不代表 RAW 内部处理、寄存器/标定、真机画质或硬件验收。</div>");
    } else if (fixed_eq(report->provenance, sizeof(report->provenance), "device_record")) {
        sink_lit(sink, "<div class=\"banner\"><b>来源声明 device_record（工具不核验来源）</b>：仅本地日志字段/证据一致性检查，"
                       "不代表真实设备身份、传感器、寄存器/标定或硬件验收。</div>");
    } else {
        sink_lit(sink, "<div class=\"banner\"><b>来源声明未验证</b>：provenance = <code>");
        sink_esc_or_dash(sink, report->provenance, sizeof(report->provenance));
        sink_lit(sink, "</code>；本页仅展示本地报告字段，不代表真机画质或硬件验收。</div>");
    }
}

/* ------------------------------------------------------------------------- */
/* Metric summaries and tables                                               */
/* ------------------------------------------------------------------------- */

static bool metric_value_is_zero(const char *value, size_t cap)
{
    char buf[ISP_EVAL_HTML_VALUE_TEXT_MAX + 1u];
    size_t len = bounded_len(value, cap);
    char *end = NULL;
    double parsed;

    if (len == 0u) {
        return false;
    }
    if (len > sizeof(buf) - 1u) {
        return false;
    }
    memcpy(buf, value, len);
    buf[len] = '\0';
    errno = 0;
    parsed = strtod(buf, &end);
    if (errno != 0 || end == buf || end == NULL || *end != '\0') {
        return false;
    }
    return parsed == 0.0;
}

static const char *a_b_label(const isp_eval_html_report *report)
{
    return report->kind == ISP_EVAL_HTML_KIND_TRACE ? "A 臂（基线/前）" : "OFF（A 臂）";
}

static const char *b_b_label(const isp_eval_html_report *report)
{
    return report->kind == ISP_EVAL_HTML_KIND_TRACE ? "B 臂（候选/后）" : "ON（B 臂）";
}

static void sink_metric_card(html_sink *sink, const isp_eval_html_report *report, const isp_eval_html_metric *metric)
{
    sink_lit(sink, "<article class=\"metric-card");
    if (!metric->valid) {
        sink_lit(sink, " invalid");
    }
    sink_lit(sink, "\">\n<div class=\"metric-head\">");
    sink_lit(sink, "<span class=\"pill");
    if (role_is(metric, "target")) {
        sink_lit(sink, " st-info");
    } else if (role_is(metric, "side_effect")) {
        sink_lit(sink, " st-neutral");
    }
    sink_lit(sink, "\">");
    sink_lit(sink, role_zh(metric->role, sizeof(metric->role)));
    sink_lit(sink, "</span><code>");
    sink_esc(sink, metric->id, sizeof(metric->id));
    sink_lit(sink, "</code></div>\n");
    sink_lit(sink, "<div class=\"metric-label\">");
    sink_esc_or_dash(sink, metric->label, sizeof(metric->label));
    sink_lit(sink, "</div>\n");
    if (metric->valid) {
        sink_lit(sink, "<div class=\"metric-values\">");
        sink_lit(sink, "<span>");
        sink_lit(sink, a_b_label(report));
        sink_lit(sink, "：<b>");
        sink_esc_or_dash(sink, metric->a_value, sizeof(metric->a_value));
        sink_lit(sink, "</b></span><span>");
        sink_lit(sink, b_b_label(report));
        sink_lit(sink, "：<b>");
        sink_esc_or_dash(sink, metric->b_value, sizeof(metric->b_value));
        sink_lit(sink, "</b></span><span>差量 (B−A)：<b>");
        sink_esc_or_dash(sink, metric->delta, sizeof(metric->delta));
        sink_lit(sink, "</b></span><span>单位：<b>");
        sink_esc_or_dash(sink, metric->unit, sizeof(metric->unit));
        sink_lit(sink, "</b></span><span>方向：<b>");
        sink_lit(sink, direction_zh(metric->direction, sizeof(metric->direction)));
        sink_lit(sink, "</b> <code>");
        sink_esc(sink, metric->direction, sizeof(metric->direction));
        sink_lit(sink, "</code></span></div>\n");
    } else {
        sink_lit(sink, "<div class=\"invalid-text\">无效：");
        sink_esc_or_dash(sink, metric->invalid_reason, sizeof(metric->invalid_reason));
        sink_lit(sink, "</div>\n<div class=\"metric-values\"><span>数值：—（报告未提供有效数值，不按 0 处理）</span>"
                       "<span>单位：");
        sink_esc_or_dash(sink, metric->unit, sizeof(metric->unit));
        sink_lit(sink, "</span><span>方向：");
        sink_lit(sink, direction_zh(metric->direction, sizeof(metric->direction)));
        sink_lit(sink, " <code>");
        sink_esc(sink, metric->direction, sizeof(metric->direction));
        sink_lit(sink, "</code></span></div>\n");
    }
    sink_lit(sink, "</article>\n");
}

static void sink_metrics_table(html_sink *sink, const isp_eval_html_report *report)
{
    size_t i;

    sink_lit(sink, "<details class=\"fold\" open><summary>完整指标表（");
    sink_uint(sink, (unsigned long)report->metric_count);
    sink_lit(sink, " 项，可折叠）</summary>\n<div class=\"table-wrap\"><table>\n<thead><tr>"
                   "<th>#</th><th>指标 ID</th><th>说明</th><th>角色</th><th>方向</th><th>单位</th>"
                   "<th>");
    sink_lit(sink, a_b_label(report));
    sink_lit(sink, "</th><th>");
    sink_lit(sink, b_b_label(report));
    sink_lit(sink, "</th><th>差量 (B−A)</th><th>有效</th><th>无效原因</th></tr></thead>\n<tbody>\n");
    for (i = 0; i < report->metric_count; ++i) {
        const isp_eval_html_metric *metric = &report->metrics[i];
        sink_lit(sink, "<tr><td class=\"num\">");
        sink_uint(sink, (unsigned long)(i + 1u));
        sink_lit(sink, "</td><td><code>");
        sink_esc(sink, metric->id, sizeof(metric->id));
        sink_lit(sink, "</code></td><td>");
        sink_esc_or_dash(sink, metric->label, sizeof(metric->label));
        sink_lit(sink, "</td><td>");
        sink_lit(sink, role_zh(metric->role, sizeof(metric->role)));
        sink_lit(sink, " <code>");
        sink_esc(sink, metric->role, sizeof(metric->role));
        sink_lit(sink, "</code></td><td>");
        sink_lit(sink, direction_zh(metric->direction, sizeof(metric->direction)));
        sink_lit(sink, " <code>");
        sink_esc(sink, metric->direction, sizeof(metric->direction));
        sink_lit(sink, "</code></td><td>");
        sink_esc_or_dash(sink, metric->unit, sizeof(metric->unit));
        sink_lit(sink, "</td><td class=\"num\">");
        if (metric->valid) {
            sink_esc_or_dash(sink, metric->a_value, sizeof(metric->a_value));
        } else {
            sink_lit(sink, "—");
        }
        sink_lit(sink, "</td><td class=\"num\">");
        if (metric->valid) {
            sink_esc_or_dash(sink, metric->b_value, sizeof(metric->b_value));
        } else {
            sink_lit(sink, "—");
        }
        sink_lit(sink, "</td><td class=\"num\">");
        if (metric->valid) {
            sink_esc_or_dash(sink, metric->delta, sizeof(metric->delta));
        } else {
            sink_lit(sink, "—");
        }
        sink_lit(sink, "</td><td>");
        if (metric->valid) {
            sink_lit(sink, "有效（true）");
        } else {
            sink_lit(sink, "<span class=\"invalid-text\">无效（false）</span>");
        }
        sink_lit(sink, "</td><td>");
        if (metric->valid) {
            sink_lit(sink, "—");
        } else {
            sink_esc_or_dash(sink, metric->invalid_reason, sizeof(metric->invalid_reason));
        }
        sink_lit(sink, "</td></tr>\n");
    }
    sink_lit(sink, "</tbody></table></div></details>\n");
}

/* ------------------------------------------------------------------------- */
/* Embedded image validation                                                 */
/* ------------------------------------------------------------------------- */

typedef struct image_check {
    bool ok;
    const char *reason;
    size_t reason_len;
    const char *uri;
    size_t uri_len;
} image_check;

static bool base64_payload_ok(const char *payload, size_t len)
{
    size_t i;
    bool padding_started = false;

    if (len == 0u || (len % 4u) != 0u) {
        return false;
    }
    for (i = 0; i < len; ++i) {
        char c = payload[i];
        if (c == '=') {
            if (i + 2u < len) {
                return false;
            }
            padding_started = true;
            continue;
        }
        if (padding_started) {
            return false;
        }
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '+' || c == '/')) {
            return false;
        }
    }
    return true;
}

static void image_check_set_reason(image_check *check, const char *reason, size_t reason_len)
{
    check->ok = false;
    check->reason = reason;
    check->reason_len = reason_len;
}

static void check_html_image(const isp_eval_html_image *image, const isp_eval_html_images *images, image_check *out)
{
    static const char *const k_prefixes[] = {
        "data:image/png;base64,",
        "data:image/bmp;base64,",
        "data:image/jpeg;base64,",
        "data:image/gif;base64,",
        "data:image/webp;base64,",
    };
    static const char k_literal_missing[] = "未提供嵌入图像";
    static const char k_literal_default_error[] = "图像不可用（未记录原因）";
    const char *uri;
    size_t uri_len = 0;
    size_t i;
    bool prefix_ok = false;
    size_t prefix_len = 0;

    memset(out, 0, sizeof(*out));
    if (image == NULL) {
        if (images != NULL && bounded_len(images->error, sizeof(images->error)) > 0u) {
            out->reason = images->error;
            out->reason_len = bounded_len(images->error, sizeof(images->error));
        } else {
            out->reason = k_literal_missing;
            out->reason_len = strlen(k_literal_missing);
        }
        out->ok = false;
        return;
    }
    if (!image->present) {
        size_t err_len = bounded_len(image->error, sizeof(image->error));
        if (err_len > 0u) {
            out->reason = image->error;
            out->reason_len = err_len;
        } else {
            out->reason = k_literal_default_error;
            out->reason_len = strlen(k_literal_default_error);
        }
        out->ok = false;
        return;
    }
    if (image->width == 0u || image->height == 0u) {
        image_check_set_reason(out, "图像尺寸信息无效", strlen("图像尺寸信息无效"));
        return;
    }
    if (image->width > ISP_EVAL_HTML_MAX_IMAGE_DIMENSION || image->height > ISP_EVAL_HTML_MAX_IMAGE_DIMENSION ||
        (uint64_t)image->width * (uint64_t)image->height > (uint64_t)ISP_EVAL_HTML_MAX_IMAGE_PIXELS) {
        image_check_set_reason(out, "图像尺寸超出资源限制", strlen("图像尺寸超出资源限制"));
        return;
    }
    if (image->data_uri == NULL) {
        image_check_set_reason(out, "图像数据缺失", strlen("图像数据缺失"));
        return;
    }
    uri = image->data_uri;
    {
        const char *nul = (const char *)memchr(uri, '\0', (size_t)ISP_EVAL_HTML_MAX_IMAGE_DATA_URI_BYTES + 1u);
        if (nul == NULL) {
            image_check_set_reason(out, "图像 data URI 超过大小限制或缺少结尾", strlen("图像 data URI 超过大小限制或缺少结尾"));
            return;
        }
        uri_len = (size_t)(nul - uri);
    }
    if (uri_len == 0u) {
        image_check_set_reason(out, "图像 data URI 为空", strlen("图像 data URI 为空"));
        return;
    }
    for (i = 0; i < sizeof(k_prefixes) / sizeof(k_prefixes[0]); ++i) {
        size_t len = strlen(k_prefixes[i]);
        if (uri_len > len && memcmp(uri, k_prefixes[i], len) == 0) {
            prefix_ok = true;
            prefix_len = len;
            break;
        }
    }
    if (!prefix_ok) {
        image_check_set_reason(out, "图像 data URI 不是允许的内嵌位图 data:image/*;base64 格式", strlen("图像 data URI 不是允许的内嵌位图 data:image/*;base64 格式"));
        return;
    }
    if (!base64_payload_ok(uri + prefix_len, uri_len - prefix_len)) {
        image_check_set_reason(out, "图像 data URI 的 base64 数据无效", strlen("图像 data URI 的 base64 数据无效"));
        return;
    }
    out->ok = true;
    out->uri = uri;
    out->uri_len = uri_len;
}

typedef struct missing_image_note {
    const char *roi;
    size_t roi_cap;
    const char *kind;
    const char *reason;
    size_t reason_len;
} missing_image_note;

typedef struct render_state {
    html_sink *sink;
    const isp_eval_html_report *report;
    const isp_eval_html_images *images;
    size_t total_image_bytes;
    missing_image_note missing[ISP_EVAL_HTML_MAX_CROPS * 4u];
    size_t missing_count;
} render_state;

static const isp_eval_html_roi_images *find_roi_images(const isp_eval_html_images *images, const char *roi, size_t roi_cap)
{
    size_t i;
    size_t len = bounded_len(roi, roi_cap);

    if (images == NULL || images->rois == NULL) {
        return NULL;
    }
    for (i = 0; i < images->roi_count; ++i) {
        const char *candidate = images->rois[i].roi;
        if (bounded_len(candidate, sizeof(images->rois[i].roi)) == len &&
            (len == 0u || memcmp(candidate, roi, len) == 0)) {
            return &images->rois[i];
        }
    }
    return NULL;
}

/* ------------------------------------------------------------------------- */
/* Header + first-screen explanation                                         */
/* ------------------------------------------------------------------------- */

static const isp_eval_html_metric *find_target_metric(const isp_eval_html_report *report, bool want_valid)
{
    size_t i;

    for (i = 0; i < report->metric_count; ++i) {
        const isp_eval_html_metric *metric = &report->metrics[i];
        if (role_is(metric, "target") && metric->valid == want_valid) {
            return metric;
        }
    }
    return NULL;
}

static void sink_metric_explain_data(html_sink *sink, const isp_eval_html_metric *metric)
{
    if (metric == NULL) {
        return;
    }
    if (metric->valid) {
        sink_lit(sink, "主要目标指标 <code>");
        sink_esc(sink, metric->id, sizeof(metric->id));
        sink_lit(sink, "</code> 从 <b>");
        sink_esc_or_dash(sink, metric->a_value, sizeof(metric->a_value));
        sink_lit(sink, "</b> 变为 <b>");
        sink_esc_or_dash(sink, metric->b_value, sizeof(metric->b_value));
        sink_lit(sink, "</b> ");
        sink_esc_or_dash(sink, metric->unit, sizeof(metric->unit));
        sink_lit(sink, "（差量 <b>");
        sink_esc_or_dash(sink, metric->delta, sizeof(metric->delta));
        sink_lit(sink, "</b>，方向：");
        sink_lit(sink, direction_zh(metric->direction, sizeof(metric->direction)));
        sink_lit(sink, "）");
    } else {
        sink_lit(sink, "目标指标 <code>");
        sink_esc(sink, metric->id, sizeof(metric->id));
        sink_lit(sink, "</code> 无效（");
        sink_esc_or_dash(sink, metric->invalid_reason, sizeof(metric->invalid_reason));
        sink_lit(sink, "）");
    }
}

static void sink_explanation(html_sink *sink, const isp_eval_html_report *report)
{
    const isp_eval_html_metric *target_valid = find_target_metric(report, true);
    const isp_eval_html_metric *target_any = find_target_metric(report, false);
    const isp_eval_html_metric *target_metric = target_valid != NULL ? target_valid : target_any;
    bool synthetic = fixed_eq(report->provenance, sizeof(report->provenance), "synthetic_selfcheck");

    sink_lit(sink, "<p class=\"explain\"><b>一句话解读：</b>");
    if (report->kind == ISP_EVAL_HTML_KIND_IMAGE_RUN) {
        sink_lit(sink, "结论为“");
        sink_lit(sink, verdict_zh(report->verdict, sizeof(report->verdict)));
        sink_lit(sink, "（");
        sink_esc_or_dash(sink, report->verdict, sizeof(report->verdict));
        sink_lit(sink, "）”，原因：");
        sink_esc_or_dash(sink, report->verdict_reason, sizeof(report->verdict_reason));
        sink_lit(sink, "；");
        if (target_metric != NULL) {
            sink_metric_explain_data(sink, target_metric);
        } else {
            sink_lit(sink, "报告未提供目标指标");
        }
        sink_lit(sink, "；副作用为“");
        sink_lit(sink, report_side_effect_zh(report));
        sink_lit(sink, "（");
        sink_esc_or_dash(sink, report->side_effect, sizeof(report->side_effect));
        sink_lit(sink, "）”");
    } else {
        sink_lit(sink, "受控 A/B 为“");
        sink_lit(sink, controlled_zh(report->controlled_ab, sizeof(report->controlled_ab)));
        sink_lit(sink, "（");
        sink_esc_or_dash(sink, report->controlled_ab, sizeof(report->controlled_ab));
        sink_lit(sink, "）”，原因：");
        sink_esc_or_dash(sink, report->controlled_ab_reason, sizeof(report->controlled_ab_reason));
        sink_lit(sink, "；日志格式");
        sink_lit(sink, log_format_zh(report->log_format, sizeof(report->log_format)));
        sink_lit(sink, "（");
        sink_esc_or_dash(sink, report->log_format, sizeof(report->log_format));
        sink_lit(sink, "）；硬件证据");
        sink_lit(sink, hardware_zh(report->hardware_evidence, sizeof(report->hardware_evidence)));
        sink_lit(sink, "（");
        sink_esc_or_dash(sink, report->hardware_evidence, sizeof(report->hardware_evidence));
        sink_lit(sink, "），原因：");
        sink_esc_or_dash(sink, report->hardware_evidence_reason, sizeof(report->hardware_evidence_reason));
        sink_lit(sink, "；代价");
        sink_lit(sink, side_effect_zh(report->side_effect, sizeof(report->side_effect)));
        sink_lit(sink, "（");
        sink_esc_or_dash(sink, report->side_effect, sizeof(report->side_effect));
        sink_lit(sink, "）");
        if (target_metric != NULL) {
            sink_lit(sink, "；");
            sink_metric_explain_data(sink, target_metric);
        } else {
            sink_lit(sink, "；报告未提供目标指标");
        }
    }
    if (synthetic) {
        sink_lit(sink, "；来源为合成自检（非真机）");
    }
    sink_lit(sink, "。</p>\n");
}

static void sink_result_card(html_sink *sink, const char *label, const char *css_class, const char *zh, const char *value,
                             size_t cap)
{
    sink_lit(sink, "<div class=\"result-card\"><span class=\"label\">");
    sink_lit(sink, label);
    sink_lit(sink, "</span><span class=\"value\">");
    sink_pill(sink, css_class, zh, value, cap);
    sink_lit(sink, "</span></div>\n");
}

static void sink_header(render_state *state)
{
    html_sink *sink = state->sink;
    const isp_eval_html_report *report = state->report;
    const char *prov_class = NULL;
    const char *prov_text = provenance_label(report, &prov_class);

    sink_lit(sink, "<header class=\"hero\">\n<div class=\"eyebrow\">isp-eval · 离线视觉报告 · ");
    sink_lit(sink, report->kind == ISP_EVAL_HTML_KIND_TRACE ? "日志 trace" : "图像 run");
    sink_lit(sink, "</div>\n<h1>");
    sink_esc_or_dash(sink, report->case_id, sizeof(report->case_id));
    sink_lit(sink, "</h1>\n<p class=\"meta\">模块 <code>");
    sink_esc_or_dash(sink, report->module, sizeof(report->module));
    sink_lit(sink, "</code> · 场景 <code>");
    sink_esc_or_dash(sink, report->scene, sizeof(report->scene));
    sink_lit(sink, "</code></p>\n<div class=\"badges\"><span class=\"");
    sink_lit(sink, prov_class);
    sink_lit(sink, "\">");
    sink_lit(sink, prov_text);
    sink_lit(sink, "</span>");
    if (fixed_eq(report->provenance, sizeof(report->provenance), "synthetic_selfcheck")) {
        sink_lit(sink, "<span class=\"badge badge-synth\">合成自检 · 非真机/非硬件验收</span>");
    }
    if (report->kind == ISP_EVAL_HTML_KIND_IMAGE_RUN &&
        !fixed_eq(report->switch_confirmed, sizeof(report->switch_confirmed), "yes")) {
        sink_lit(sink, "<span class=\"badge st-warn\">开关未确认 switch_confirmed=no</span>");
    }
    sink_lit(sink, "</div>\n");
    sink_provenance_banner(sink, report);
    sink_lit(sink, "<div class=\"result-grid\">\n");
    if (report->kind == ISP_EVAL_HTML_KIND_IMAGE_RUN) {
        sink_result_card(sink, "结论", verdict_class(report->verdict, sizeof(report->verdict)),
                         verdict_zh(report->verdict, sizeof(report->verdict)), report->verdict, sizeof(report->verdict));
        sink_result_card(sink, "副作用", side_effect_class(report->side_effect, sizeof(report->side_effect)),
                         report_side_effect_zh(report), report->side_effect,
                         sizeof(report->side_effect));
        sink_lit(sink, "<div class=\"result-card\"><span class=\"label\">开关确认</span><span class=\"value\">");
        sink_lit(sink, "<span class=\"pill ");
        if (fixed_eq(report->switch_confirmed, sizeof(report->switch_confirmed), "yes")) {
            sink_lit(sink, "st-good");
        } else {
            sink_lit(sink, "st-warn");
        }
        sink_lit(sink, "\">");
        sink_esc_or_dash(sink, report->switch_confirmed, sizeof(report->switch_confirmed));
        sink_lit(sink, "</span></span></div>\n");
    } else {
        sink_result_card(sink, "日志格式 log_format", log_format_class(report->log_format, sizeof(report->log_format)),
                         log_format_zh(report->log_format, sizeof(report->log_format)), report->log_format,
                         sizeof(report->log_format));
        sink_result_card(sink, "受控 A/B controlled_ab", controlled_class(report->controlled_ab, sizeof(report->controlled_ab)),
                         controlled_zh(report->controlled_ab, sizeof(report->controlled_ab)), report->controlled_ab,
                         sizeof(report->controlled_ab));
        sink_result_card(sink, "硬件证据 hardware_evidence",
                         hardware_class(report->hardware_evidence, sizeof(report->hardware_evidence)),
                         hardware_zh(report->hardware_evidence, sizeof(report->hardware_evidence)),
                         report->hardware_evidence, sizeof(report->hardware_evidence));
        sink_result_card(sink, "代价 side_effect", side_effect_class(report->side_effect, sizeof(report->side_effect)),
                         side_effect_zh(report->side_effect, sizeof(report->side_effect)), report->side_effect,
                         sizeof(report->side_effect));
    }
    sink_lit(sink, "</div>\n");
    sink_explanation(sink, report);
    sink_lit(sink, "</header>\n");
}

/* ------------------------------------------------------------------------- */
/* Conclusion details / main benefit and cost                                */
/* ------------------------------------------------------------------------- */

static void sink_enhanced_report_context(html_sink *sink, const isp_eval_html_report *report)
{
    if (is_chart_report(report)) {
        sink_lit(sink, "<p class=\"caption\"><b>解读范围：</b>中性和真彩区域是操作者声明的输入前提；"
                       "工具不验证标板材料或色彩来源。</p>\n");
    } else if (is_multiframe_nr_report(report)) {
        sink_lit(sink, "<p class=\"caption\"><b>解读范围：</b>静态须由操作者确认；"
                       "工具不能仅凭输出证明现场静止或帧的来源。</p>\n");
    } else {
        return;
    }
    sink_lit(sink, "<p class=\"caption\"><code>clean</code> 只表示已测保护区未发现超出规则的损害，"
                   "不代表真实画质无损。无效指标不等于零；<code>metrics.csv</code> 应与 "
                   "<code>summary.txt</code> 的判定、原因和代价说明一并解读。");
    if (fixed_eq(report->verdict, sizeof(report->verdict), "unverified") &&
        fixed_eq(report->side_effect, sizeof(report->side_effect), "cost")) {
        sink_lit(sink, "目标未验证，仍需单独看待已测代价；不能据此认定改善。");
    }
    sink_lit(sink, "</p>\n");
}

static void sink_conclusion_section(render_state *state)
{
    html_sink *sink = state->sink;
    const isp_eval_html_report *report = state->report;

    sink_lit(sink, "<section>\n<h2>");
    sink_lit(sink, report->kind == ISP_EVAL_HTML_KIND_TRACE ? "三轴结论与代价（分列）" : "结论与报告说明");
    sink_lit(sink, "</h2>\n");
    if (report->kind == ISP_EVAL_HTML_KIND_IMAGE_RUN) {
        sink_lit(sink, "<p><b>结论 verdict：</b>");
        sink_pill(sink, verdict_class(report->verdict, sizeof(report->verdict)),
                  verdict_zh(report->verdict, sizeof(report->verdict)), report->verdict, sizeof(report->verdict));
        sink_lit(sink, "　<b>原因：</b><code>");
        sink_esc_or_dash(sink, report->verdict_reason, sizeof(report->verdict_reason));
        sink_lit(sink, "</code></p>\n<p><b>副作用 side_effect：</b>");
        sink_pill(sink, side_effect_class(report->side_effect, sizeof(report->side_effect)),
                  report_side_effect_zh(report), report->side_effect,
                  sizeof(report->side_effect));
        sink_lit(sink, "　<b>说明：</b><code>");
        sink_esc_or_dash(sink, report->side_effect_note, sizeof(report->side_effect_note));
        sink_lit(sink, "</code></p>\n<p><b>报告说明 data_note：</b>");
        sink_esc_or_dash(sink, report->data_note, sizeof(report->data_note));
        sink_lit(sink, "</p>\n");
        sink_enhanced_report_context(sink, report);
    } else {
        sink_lit(sink, "<p><b>日志格式 log_format：</b>");
        sink_pill(sink, log_format_class(report->log_format, sizeof(report->log_format)),
                  log_format_zh(report->log_format, sizeof(report->log_format)), report->log_format,
                  sizeof(report->log_format));
        sink_lit(sink, "　<b>原因：</b><code>");
        sink_esc_or_dash(sink, report->log_format_reason, sizeof(report->log_format_reason));
        sink_lit(sink, "</code></p>\n<p><b>受控 A/B controlled_ab：</b>");
        sink_pill(sink, controlled_class(report->controlled_ab, sizeof(report->controlled_ab)),
                  controlled_zh(report->controlled_ab, sizeof(report->controlled_ab)), report->controlled_ab,
                  sizeof(report->controlled_ab));
        sink_lit(sink, "　<b>原因：</b><code>");
        sink_esc_or_dash(sink, report->controlled_ab_reason, sizeof(report->controlled_ab_reason));
        sink_lit(sink, "</code></p>\n<p><b>硬件证据 hardware_evidence（仅本地日志字段一致性）：</b>");
        sink_pill(sink, hardware_class(report->hardware_evidence, sizeof(report->hardware_evidence)),
                  hardware_zh(report->hardware_evidence, sizeof(report->hardware_evidence)), report->hardware_evidence,
                  sizeof(report->hardware_evidence));
        sink_lit(sink, "　<b>原因：</b><code>");
        sink_esc_or_dash(sink, report->hardware_evidence_reason, sizeof(report->hardware_evidence_reason));
        sink_lit(sink, "</code></p>\n<p><b>代价/副作用 side_effect（独立）：</b>");
        sink_pill(sink, side_effect_class(report->side_effect, sizeof(report->side_effect)),
                  side_effect_zh(report->side_effect, sizeof(report->side_effect)), report->side_effect,
                  sizeof(report->side_effect));
        sink_lit(sink, "　<b>说明：</b><code>");
        sink_esc_or_dash(sink, report->side_effect_note, sizeof(report->side_effect_note));
        sink_lit(sink, "</code></p>\n<p><b>报告说明 data_note：</b>");
        sink_esc_or_dash(sink, report->data_note, sizeof(report->data_note));
        sink_lit(sink, "</p>\n");
    }
    sink_lit(sink, "</section>\n");
}

static void sink_benefit_cost_section(render_state *state)
{
    html_sink *sink = state->sink;
    const isp_eval_html_report *report = state->report;
    size_t i;
    size_t target_count = 0;
    size_t side_count = 0;
    size_t side_shown = 0;

    sink_lit(sink, "<section>\n<h2>主收益与代价摘要</h2>\n<h3>目标指标（主收益 / 目标变化）</h3>\n");
    for (i = 0; i < report->metric_count; ++i) {
        if (role_is(&report->metrics[i], "target")) {
            ++target_count;
        }
    }
    if (target_count == 0u) {
        sink_lit(sink, "<p class=\"muted\">报告未提供 role=target 的目标指标。</p>\n");
    } else {
        sink_lit(sink, "<div class=\"cards\">\n");
        for (i = 0; i < report->metric_count; ++i) {
            if (role_is(&report->metrics[i], "target")) {
                sink_metric_card(sink, report, &report->metrics[i]);
            }
        }
        sink_lit(sink, "</div>\n");
    }

    sink_lit(sink, "<h3>副作用指标与代价</h3>\n");
    for (i = 0; i < report->metric_count; ++i) {
        if (role_is(&report->metrics[i], "side_effect")) {
            ++side_count;
        }
    }
    if (side_count == 0u) {
        sink_lit(sink, "<p class=\"muted\">报告未提供 role=side_effect 的副作用指标；代价状态见结论区。</p>\n");
    } else {
        sink_lit(sink, "<div class=\"cards\">\n");
        for (i = 0; i < report->metric_count; ++i) {
            const isp_eval_html_metric *metric = &report->metrics[i];
            if (!role_is(metric, "side_effect")) {
                continue;
            }
            if (!metric->valid || !metric_value_is_zero(metric->delta, sizeof(metric->delta))) {
                sink_metric_card(sink, report, metric);
                ++side_shown;
            }
        }
        sink_lit(sink, "</div>\n");
        if (side_shown == 0u) {
            sink_lit(sink, "<p class=\"muted\">副作用指标共 ");
            sink_uint(sink, (unsigned long)side_count);
            sink_lit(sink, " 项，报告差量均为 0；完整数值见下方指标表。</p>\n");
        } else if (side_shown < side_count) {
            sink_lit(sink, "<p class=\"caption\">上方列出报告中有非零差量或无效的副作用指标（其余 ");
            sink_uint(sink, (unsigned long)(side_count - side_shown));
            sink_lit(sink, " 项差量为 0，完整列表见下方指标表）。</p>\n");
        } else {
            sink_lit(sink, "<p class=\"caption\">上方列出报告中有非零差量或无效的全部副作用指标"
                           "（完整列表见下方指标表）。</p>\n");
        }
    }
    sink_lit(sink, "<p class=\"caption\">摘要只引用报告既有字段与数值：不跨单位评分，不补造阈值、百分比或时间序列。</p>\n");
    sink_lit(sink, "</section>\n");
}

/* ------------------------------------------------------------------------- */
/* Crops section and missing evidence                                        */
/* ------------------------------------------------------------------------- */

typedef struct crop_kind_spec {
    const char *key;       /* "off" | "on" | "ab" | "diff" */
    const char *title;     /* visible title */
    const char *caption;   /* scale/meaning explanation */
} crop_kind_spec;

static const crop_kind_spec k_crop_kinds[4] = {
    {"off", "OFF（A 臂）", "ROI 原始像素；与 ON、差异图同一 ROI、同一尺寸、同一显示换算。"},
    {"on", "ON（B 臂）", "同一 ROI 的候选输出；与 OFF 同尺寸、同一显示换算。"},
    {"ab", "OFF｜ON 并排图", "左 OFF、右 ON，中间 4 像素灰条；宽度 = 2×ROI 宽度 + 4。"},
    {"diff", "绝对差异图 |OFF−ON|", "逐通道绝对差 0–255，不放大、不缩放；0 表示相同，亮色仅表示差异大，不代表改善方向。"},
};

static const isp_eval_html_image *crop_image_at(const isp_eval_html_roi_images *roi_images, size_t kind_index)
{
    if (roi_images == NULL) {
        return NULL;
    }
    switch (kind_index) {
    case 0:
        return &roi_images->off;
    case 1:
        return &roi_images->on;
    case 2:
        return &roi_images->ab;
    default:
        return &roi_images->diff;
    }
}

static void record_missing_image(render_state *state, const char *roi, size_t roi_cap, const char *kind,
                                 const image_check *check)
{
    if (state->missing_count >= (size_t)(ISP_EVAL_HTML_MAX_CROPS * 4u)) {
        return;
    }
    state->missing[state->missing_count].roi = roi;
    state->missing[state->missing_count].roi_cap = roi_cap;
    state->missing[state->missing_count].kind = kind;
    state->missing[state->missing_count].reason = check->reason;
    state->missing[state->missing_count].reason_len = check->reason_len;
    ++state->missing_count;
}

static void sink_crops_section(render_state *state)
{
    html_sink *sink = state->sink;
    const isp_eval_html_report *report = state->report;
    size_t i;
    size_t k;

    if (report->kind != ISP_EVAL_HTML_KIND_IMAGE_RUN) {
        return;
    }
    sink_lit(sink, "<section>\n<h2>局部图像对照（同一 ROI）</h2>\n");
    sink_lit(sink, "<p class=\"caption\">每个 ROI 展示报告 crops/ 引用的 OFF（A 臂）、ON（B 臂）、并排图与逐通道绝对差异图；"
                   "同一 ROI 内各图尺寸对应一致，并排图宽度 = 2×ROI 宽度 + 4 像素灰条。差异图取值 0–255，不放大、不缩放，"
                   "0 表示两臂相同，亮色仅表示差异大，不代表改善方向。点击“查看原尺寸”可切换为原始像素显示（仅 CSS，无 JavaScript）。"
                   "所有图像均为报告引用的内嵌 data: 图像，无外链、无网络请求。</p>\n");
    if (is_multiframe_nr_report(report)) {
        sink_lit(sink, "<p class=\"caption\">若有裁图，只展示一个 A/B 帧对；时域降噪指标来自计分范围内的跨帧统计。"
                       "单帧裁图不能证明多帧效果。</p>\n");
    }
    if (report->crop_count == 0u && report->crop_error_count == 0u) {
        sink_lit(sink, "<p class=\"note warn\">报告未提供任何局部图记录（无 crop 行）；本页不生成占位图或虚构图像。</p>\n");
    }
    for (i = 0; i < report->crop_count; ++i) {
        const isp_eval_html_crop_entry *crop = &report->crops[i];
        const isp_eval_html_roi_images *roi_images = find_roi_images(state->images, crop->roi, sizeof(crop->roi));

        sink_lit(sink, "<div class=\"crop-roi\">\n<h3>ROI：<code>");
        sink_esc(sink, crop->roi, sizeof(crop->roi));
        sink_lit(sink, "</code></h3>\n<p class=\"caption\">比例说明：OFF、ON 与绝对差异图为同一 ROI 尺寸；"
                       "并排图为 2×ROI 宽 + 4 像素灰条；各图实际像素尺寸标注在标题中，可切换查看原尺寸。</p>\n");
        sink_lit(sink, "<div class=\"crop-grid\">\n");
        for (k = 0; k < 4u; ++k) {
            const isp_eval_html_image *image = crop_image_at(roi_images, k);
            image_check check;
            char element_id[48];

            check_html_image(image, state->images, &check);
            sink_lit(sink, "<figure class=\"crop-figure\">\n<figcaption>");
            sink_lit(sink, k_crop_kinds[k].title);
            if (check.ok) {
                sink_lit(sink, " <span class=\"muted\">");
                sink_uint(sink, (unsigned long)image->width);
                sink_lit(sink, "×");
                sink_uint(sink, (unsigned long)image->height);
                sink_lit(sink, " 像素</span>");
            }
            sink_lit(sink, "</figcaption>\n");
            if (check.ok) {
                if (state->total_image_bytes > (size_t)ISP_EVAL_HTML_MAX_TOTAL_IMAGE_BYTES - check.uri_len) {
                    sink_fail(sink, ISP_EVAL_ERR_UNSUPPORTED, "total embedded image size exceeds maximum allowed bytes");
                    return;
                }
                state->total_image_bytes += check.uri_len;
                (void)snprintf(element_id, sizeof(element_id), "orig-%lu-%lu", (unsigned long)i, (unsigned long)k);
                element_id[sizeof(element_id) - 1] = '\0';
                sink_lit(sink, "<input class=\"orig-toggle\" type=\"checkbox\" id=\"");
                sink_lit(sink, element_id);
                sink_lit(sink, "\"><label class=\"zoom-btn\" for=\"");
                sink_lit(sink, element_id);
                sink_lit(sink, "\">查看原尺寸</label>\n<div class=\"img-stage\"><img src=\"");
                sink_escape_len(sink, check.uri, check.uri_len);
                sink_lit(sink, "\" width=\"");
                sink_uint(sink, (unsigned long)image->width);
                sink_lit(sink, "\" height=\"");
                sink_uint(sink, (unsigned long)image->height);
                sink_lit(sink, "\" alt=\"ROI ");
                sink_esc(sink, crop->roi, sizeof(crop->roi));
                sink_lit(sink, " ");
                sink_lit(sink, k_crop_kinds[k].title);
                sink_lit(sink, "\"></div>\n");
            } else {
                sink_lit(sink, "<div class=\"img-missing\">该图不可用：");
                sink_escape_len(sink, check.reason, check.reason_len);
                sink_lit(sink, "</div>\n");
                record_missing_image(state, crop->roi, sizeof(crop->roi), k_crop_kinds[k].title, &check);
            }
            sink_lit(sink, "<div class=\"caption\">");
            sink_lit(sink, k_crop_kinds[k].caption);
            sink_lit(sink, "</div>\n</figure>\n");
        }
        sink_lit(sink, "</div>\n</div>\n");
    }
    if (report->crop_error_count > 0u) {
        sink_lit(sink, "<h3>局部图错误（crop_error）</h3>\n<ul class=\"evidence\">\n");
        for (i = 0; i < report->crop_error_count; ++i) {
            const isp_eval_html_crop_error *err_entry = &report->crop_errors[i];
            sink_lit(sink, "<li>");
            if (bounded_len(err_entry->roi, sizeof(err_entry->roi)) > 0u) {
                sink_lit(sink, "ROI <code>");
                sink_esc(sink, err_entry->roi, sizeof(err_entry->roi));
                sink_lit(sink, "</code>：");
            }
            sink_esc_or_dash(sink, err_entry->reason, sizeof(err_entry->reason));
            sink_lit(sink, "</li>\n");
        }
        sink_lit(sink, "</ul>\n");
    }
    sink_lit(sink, "</section>\n");
}

static void sink_references_block(render_state *state)
{
    html_sink *sink = state->sink;
    const isp_eval_html_report *report = state->report;
    size_t i;

    if (report->kind != ISP_EVAL_HTML_KIND_TRACE) {
        return;
    }
    sink_lit(sink, "<details class=\"fold\" open><summary>参考声明 references（");
    sink_uint(sink, (unsigned long)report->reference_count);
    sink_lit(sink, " 项）</summary>\n");
    if (report->reference_count == 0u) {
        sink_lit(sink, "<p class=\"muted\">报告未包含参考声明。</p>\n");
    } else {
        sink_lit(sink, "<div class=\"table-wrap\"><table>\n<thead><tr><th>名称</th><th>kind</th><th>present</th>"
                       "<th>valid</th><th>independent</th><th>value</th><th>unit</th><th>time_ms</th>"
                       "<th>source</th><th>missing_reason</th></tr></thead>\n<tbody>\n");
        for (i = 0; i < report->reference_count; ++i) {
            const isp_eval_html_reference *ref = &report->references[i];
            sink_lit(sink, "<tr><td><code>");
            sink_esc_or_dash(sink, ref->name, sizeof(ref->name));
            sink_lit(sink, "</code></td><td>");
            sink_esc_or_dash(sink, ref->kind, sizeof(ref->kind));
            sink_lit(sink, "</td><td>");
            sink_esc_or_dash(sink, ref->present, sizeof(ref->present));
            sink_lit(sink, "</td><td>");
            sink_esc_or_dash(sink, ref->valid, sizeof(ref->valid));
            sink_lit(sink, "</td><td>");
            sink_esc_or_dash(sink, ref->independent, sizeof(ref->independent));
            sink_lit(sink, "</td><td class=\"num\">");
            if (ref->has_value) {
                sink_esc_or_dash(sink, ref->value, sizeof(ref->value));
            } else {
                sink_lit(sink, "<span class=\"muted\">n/a</span>");
            }
            sink_lit(sink, "</td><td>");
            sink_esc_or_dash(sink, ref->unit, sizeof(ref->unit));
            sink_lit(sink, "</td><td class=\"num\">");
            if (ref->has_time_ms) {
                sink_esc_or_dash(sink, ref->time_ms, sizeof(ref->time_ms));
            } else {
                sink_lit(sink, "<span class=\"muted\">n/a</span>");
            }
            sink_lit(sink, "</td><td>");
            sink_esc_or_dash(sink, ref->source, sizeof(ref->source));
            sink_lit(sink, "</td><td>");
            sink_esc_or_dash(sink, ref->missing_reason, sizeof(ref->missing_reason));
            sink_lit(sink, "</td></tr>\n");
        }
        sink_lit(sink, "</tbody></table></div>\n");
    }
    sink_lit(sink, "</details>\n");
}

static bool reference_needs_review(const isp_eval_html_reference *ref)
{
    const char *reason;
    size_t reason_len;

    if (!fixed_eq(ref->present, sizeof(ref->present), "yes") ||
        !fixed_eq(ref->valid, sizeof(ref->valid), "yes") ||
        !fixed_eq(ref->independent, sizeof(ref->independent), "yes")) {
        return true;
    }
    reason = ref->missing_reason;
    reason_len = bounded_len(reason, sizeof(ref->missing_reason));
    if (reason_len > 0u && !(reason_len == 1u && reason[0] == '-')) {
        return true;
    }
    return false;
}

static void sink_missing_evidence_section(render_state *state)
{
    html_sink *sink = state->sink;
    const isp_eval_html_report *report = state->report;
    size_t i;
    bool any = false;

    sink_lit(sink, "<section>\n<h2>缺失证据与边界</h2>\n<ul class=\"evidence\">\n");
    if (report->kind == ISP_EVAL_HTML_KIND_IMAGE_RUN) {
        if (fixed_eq(report->verdict, sizeof(report->verdict), "unverified")) {
            sink_lit(sink, "<li>结论未验证（unverified）：");
            sink_esc_or_dash(sink, report->verdict_reason, sizeof(report->verdict_reason));
            sink_lit(sink, "</li>\n");
            any = true;
        }
        if (!fixed_eq(report->switch_confirmed, sizeof(report->switch_confirmed), "yes")) {
            sink_lit(sink, "<li>开关确认状态非 yes：<code>");
            sink_esc_or_dash(sink, report->switch_confirmed, sizeof(report->switch_confirmed));
            sink_lit(sink, "</code></li>\n");
            any = true;
        }
        if (fixed_eq(report->side_effect, sizeof(report->side_effect), "unmeasured")) {
            sink_lit(sink, "<li>副作用未测量（unmeasured）：");
            sink_esc_or_dash(sink, report->side_effect_note, sizeof(report->side_effect_note));
            sink_lit(sink, "</li>\n");
            any = true;
        }
        for (i = 0; i < report->metric_count; ++i) {
            const isp_eval_html_metric *metric = &report->metrics[i];
            if (!metric->valid) {
                sink_lit(sink, "<li>指标 <code>");
                sink_esc(sink, metric->id, sizeof(metric->id));
                sink_lit(sink, "</code> 无效：");
                sink_esc_or_dash(sink, metric->invalid_reason, sizeof(metric->invalid_reason));
                sink_lit(sink, "</li>\n");
                any = true;
            }
        }
        for (i = 0; i < report->crop_error_count; ++i) {
            const isp_eval_html_crop_error *err_entry = &report->crop_errors[i];
            sink_lit(sink, "<li>局部图错误");
            if (bounded_len(err_entry->roi, sizeof(err_entry->roi)) > 0u) {
                sink_lit(sink, "（ROI <code>");
                sink_esc(sink, err_entry->roi, sizeof(err_entry->roi));
                sink_lit(sink, "</code>）");
            } else {
                sink_lit(sink, "（全局）");
            }
            sink_lit(sink, "：");
            sink_esc_or_dash(sink, err_entry->reason, sizeof(err_entry->reason));
            sink_lit(sink, "</li>\n");
            any = true;
        }
        for (i = 0; i < state->missing_count; ++i) {
            const missing_image_note *note = &state->missing[i];
            sink_lit(sink, "<li>ROI <code>");
            sink_escape_len(sink, note->roi, bounded_len(note->roi, note->roi_cap));
            sink_lit(sink, "</code> 的 ");
            sink_lit(sink, note->kind);
            sink_lit(sink, " 图像不可用：");
            sink_escape_len(sink, note->reason, note->reason_len);
            sink_lit(sink, "</li>\n");
            any = true;
        }
        if (report->crop_count == 0u && report->crop_error_count == 0u) {
            sink_lit(sink, "<li>报告未提供局部图记录（无 crop 行）。</li>\n");
            any = true;
        }
    } else {
        if (!fixed_eq(report->log_format, sizeof(report->log_format), "valid")) {
            sink_lit(sink, "<li>日志格式状态为 ");
            sink_esc_or_dash(sink, report->log_format, sizeof(report->log_format));
            sink_lit(sink, "：");
            sink_esc_or_dash(sink, report->log_format_reason, sizeof(report->log_format_reason));
            sink_lit(sink, "</li>\n");
            any = true;
        }
        if (fixed_eq(report->controlled_ab, sizeof(report->controlled_ab), "unverified")) {
            sink_lit(sink, "<li>受控 A/B 未验证（unverified）：");
            sink_esc_or_dash(sink, report->controlled_ab_reason, sizeof(report->controlled_ab_reason));
            sink_lit(sink, "</li>\n");
            any = true;
        }
        if (!fixed_eq(report->hardware_evidence, sizeof(report->hardware_evidence), "confirmed")) {
            sink_lit(sink, "<li>硬件证据");
            if (fixed_eq(report->hardware_evidence, sizeof(report->hardware_evidence), "unverified")) {
                sink_lit(sink, "未验证（unverified）：");
            } else if (fixed_eq(report->hardware_evidence, sizeof(report->hardware_evidence), "not_confirmed")) {
                sink_lit(sink, "未确认（not_confirmed）：");
            } else if (fixed_eq(report->hardware_evidence, sizeof(report->hardware_evidence), "contradicted")) {
                sink_lit(sink, "存在矛盾（contradicted）：");
            } else {
                sink_lit(sink, "状态为 ");
                sink_esc_or_dash(sink, report->hardware_evidence, sizeof(report->hardware_evidence));
                sink_lit(sink, "：");
            }
            sink_esc_or_dash(sink, report->hardware_evidence_reason, sizeof(report->hardware_evidence_reason));
            sink_lit(sink, "</li>\n");
            any = true;
        }
        if (fixed_eq(report->side_effect, sizeof(report->side_effect), "unmeasured")) {
            sink_lit(sink, "<li>副作用/代价未测量（unmeasured）：");
            sink_esc_or_dash(sink, report->side_effect_note, sizeof(report->side_effect_note));
            sink_lit(sink, "</li>\n");
            any = true;
        }
        {
            size_t len = bounded_len(report->missing_fields, sizeof(report->missing_fields));
            if (len > 0u && !(len == 1u && report->missing_fields[0] == '-')) {
                sink_lit(sink, "<li>缺失字段 missing_fields：");
                sink_escape_len(sink, report->missing_fields, len);
                sink_lit(sink, "</li>\n");
                any = true;
            }
        }
        {
            size_t len = bounded_len(report->frame_reference_missing, sizeof(report->frame_reference_missing));
            if (len > 0u && !(len == 1u && report->frame_reference_missing[0] == '-')) {
                sink_lit(sink, "<li>帧级参考缺失 frame_reference_missing：");
                sink_escape_len(sink, report->frame_reference_missing, len);
                sink_lit(sink, "</li>\n");
                any = true;
            }
        }
        for (i = 0; i < report->reference_count; ++i) {
            const isp_eval_html_reference *ref = &report->references[i];
            if (!reference_needs_review(ref)) {
                continue;
            }
            sink_lit(sink, "<li>参考 <code>");
            sink_esc_or_dash(sink, ref->name, sizeof(ref->name));
            sink_lit(sink, "</code>：present=<code>");
            sink_esc_or_dash(sink, ref->present, sizeof(ref->present));
            sink_lit(sink, "</code>，valid=<code>");
            sink_esc_or_dash(sink, ref->valid, sizeof(ref->valid));
            sink_lit(sink, "</code>，independent=<code>");
            sink_esc_or_dash(sink, ref->independent, sizeof(ref->independent));
            sink_lit(sink, "</code>");
            {
                size_t len = bounded_len(ref->missing_reason, sizeof(ref->missing_reason));
                if (len > 0u && !(len == 1u && ref->missing_reason[0] == '-')) {
                    sink_lit(sink, "；missing_reason=<code>");
                    sink_escape_len(sink, ref->missing_reason, len);
                    sink_lit(sink, "</code>");
                }
            }
            sink_lit(sink, "</li>\n");
            any = true;
        }
        for (i = 0; i < report->metric_count; ++i) {
            const isp_eval_html_metric *metric = &report->metrics[i];
            if (!metric->valid) {
                sink_lit(sink, "<li>指标 <code>");
                sink_esc(sink, metric->id, sizeof(metric->id));
                sink_lit(sink, "</code> 无效：");
                sink_esc_or_dash(sink, metric->invalid_reason, sizeof(metric->invalid_reason));
                sink_lit(sink, "</li>\n");
                any = true;
            }
        }
        if (!any) {
            sink_lit(sink, "<li>报告未列出缺失字段、无效指标或缺失参考。</li>\n");
        }
    }
    sink_lit(sink, "</ul>\n");
    if (report->kind == ISP_EVAL_HTML_KIND_TRACE) {
        sink_lit(sink, "<p class=\"caption\">日志 trace 报告不包含 crops/ 局部图；本页不生成任何图像或伪造视觉证据。"
                       "硬件证据仅为本地日志字段/事件/参考一致性分类，不代表真实设备、传感器、寄存器/标定或真机验收。</p>\n");
        sink_references_block(state);
    }
    sink_lit(sink, "</section>\n");
}

/* ------------------------------------------------------------------------- */
/* Raw report fields and footer                                              */
/* ------------------------------------------------------------------------- */

static void sink_field_row(html_sink *sink, const char *key, const char *value, size_t cap)
{
    sink_lit(sink, "<tr><th>");
    sink_lit(sink, key);
    sink_lit(sink, "</th><td>");
    sink_esc_or_dash(sink, value, cap);
    sink_lit(sink, "</td></tr>\n");
}

static void sink_fields_section(render_state *state)
{
    html_sink *sink = state->sink;
    const isp_eval_html_report *report = state->report;

    sink_lit(sink, "<details class=\"fold\" open><summary>报告原始字段</summary>\n<div class=\"table-wrap\">"
                   "<table class=\"kv\"><tbody>\n");
    if (report->kind == ISP_EVAL_HTML_KIND_IMAGE_RUN) {
        sink_field_row(sink, "case_id", report->case_id, sizeof(report->case_id));
        sink_field_row(sink, "module", report->module, sizeof(report->module));
        sink_field_row(sink, "scene", report->scene, sizeof(report->scene));
        sink_field_row(sink, "provenance", report->provenance, sizeof(report->provenance));
        sink_field_row(sink, "data_note", report->data_note, sizeof(report->data_note));
        sink_field_row(sink, "source_id", report->source_id, sizeof(report->source_id));
        sink_field_row(sink, "source_frames", report->source_frames, sizeof(report->source_frames));
        sink_field_row(sink, "exposure_group", report->exposure_group, sizeof(report->exposure_group));
        sink_field_row(sink, "arm_a_config", report->arm_a_config, sizeof(report->arm_a_config));
        sink_field_row(sink, "arm_b_config", report->arm_b_config, sizeof(report->arm_b_config));
        sink_field_row(sink, "switch_confirmed", report->switch_confirmed, sizeof(report->switch_confirmed));
        sink_field_row(sink, "evaluator_version", report->evaluator_version, sizeof(report->evaluator_version));
        sink_field_row(sink, "contract_version", report->contract_version, sizeof(report->contract_version));
        sink_field_row(sink, "verdict", report->verdict, sizeof(report->verdict));
        sink_field_row(sink, "verdict_reason", report->verdict_reason, sizeof(report->verdict_reason));
        sink_field_row(sink, "side_effect", report->side_effect, sizeof(report->side_effect));
        sink_field_row(sink, "side_effect_note", report->side_effect_note, sizeof(report->side_effect_note));
        sink_field_row(sink, "crop_frame_offset", report->crop_frame_offset, sizeof(report->crop_frame_offset));
    } else {
        sink_field_row(sink, "trace_schema", report->trace_schema, sizeof(report->trace_schema));
        sink_field_row(sink, "module", report->module, sizeof(report->module));
        sink_field_row(sink, "trace_id", report->case_id, sizeof(report->case_id));
        sink_field_row(sink, "source", report->trace_source, sizeof(report->trace_source));
        sink_field_row(sink, "device", report->device, sizeof(report->device));
        sink_field_row(sink, "scene", report->scene, sizeof(report->scene));
        sink_field_row(sink, "provenance", report->provenance, sizeof(report->provenance));
        sink_field_row(sink, "data_note", report->data_note, sizeof(report->data_note));
        sink_field_row(sink, "time_basis", report->time_basis, sizeof(report->time_basis));
        sink_field_row(sink, "sync_tolerance_ms", report->sync_tolerance_ms, sizeof(report->sync_tolerance_ms));
        sink_field_row(sink, "frame_count", report->frame_count, sizeof(report->frame_count));
        sink_field_row(sink, "event_count", report->event_count, sizeof(report->event_count));
        sink_field_row(sink, "reference_count", report->reference_count_text, sizeof(report->reference_count_text));
        sink_field_row(sink, "log_format", report->log_format, sizeof(report->log_format));
        sink_field_row(sink, "log_format_reason", report->log_format_reason, sizeof(report->log_format_reason));
        sink_field_row(sink, "controlled_ab", report->controlled_ab, sizeof(report->controlled_ab));
        sink_field_row(sink, "controlled_ab_reason", report->controlled_ab_reason,
                       sizeof(report->controlled_ab_reason));
        sink_field_row(sink, "hardware_evidence", report->hardware_evidence, sizeof(report->hardware_evidence));
        sink_field_row(sink, "hardware_evidence_reason", report->hardware_evidence_reason,
                       sizeof(report->hardware_evidence_reason));
        sink_field_row(sink, "side_effect", report->side_effect, sizeof(report->side_effect));
        sink_field_row(sink, "side_effect_note", report->side_effect_note, sizeof(report->side_effect_note));
        sink_field_row(sink, "missing_fields", report->missing_fields, sizeof(report->missing_fields));
        sink_field_row(sink, "frame_reference_missing", report->frame_reference_missing,
                       sizeof(report->frame_reference_missing));
    }
    sink_lit(sink, "</tbody></table></div></details>\n");
}

static void sink_footer(html_sink *sink)
{
    sink_lit(sink,
             "<footer>\n"
             "<p><b>边界与生成方式：</b>本页仅由现有 v0.5 报告目录中的 <code>summary.txt</code>、"
             "<code>metrics.csv</code> 与 <code>crops/</code> 引用生成；不读取清单、原始 ISP 输出、参考图或日志 CSV，"
             "不重算指标，不改变判据。报告结论不等同于真机画质、硬件执行或验收。</p>\n"
             "<p><b>离线单文件：</b>内联样式、无 JavaScript、无外链、无网络请求（CSP 限制仅内联样式与 "
             "<code>data:</code> 图像）。差异图仅表示 OFF/ON 绝对差（0–255，不放大），不代表改善方向；"
             "不跨单位评分，不提供未给出的阈值或时间序列。</p>\n"
             "</footer>\n");
}

/* ------------------------------------------------------------------------- */
/* Document assembly                                                         */
/* ------------------------------------------------------------------------- */

static void render_document(render_state *state)
{
    html_sink *sink = state->sink;

    sink_lit(sink, "<!DOCTYPE html>\n<html lang=\"zh-CN\">\n<head>\n<meta charset=\"utf-8\">\n"
                   "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n"
                   "<meta name=\"color-scheme\" content=\"light dark\">\n"
                   "<meta name=\"referrer\" content=\"no-referrer\">\n"
                   "<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; img-src data:; "
                   "style-src 'unsafe-inline'; base-uri 'none'; form-action 'none'\">\n<title>isp-eval 视觉报告 — ");
    sink_esc_or_dash(sink, state->report->case_id, sizeof(state->report->case_id));
    sink_lit(sink, " / ");
    sink_esc_or_dash(sink, state->report->module, sizeof(state->report->module));
    sink_lit(sink, "</title>\n<style>\n");
    {
        size_t style_index;
        for (style_index = 0; style_index < isp_eval_html_style_part_count(); ++style_index) {
            sink_lit(sink, isp_eval_html_style_part(style_index));
        }
    }
    sink_lit(sink, "</style>\n</head>\n<body>\n<main>\n");
    if (sink->failed) {
        return;
    }
    sink_header(state);
    sink_conclusion_section(state);
    sink_benefit_cost_section(state);
    if (state->report->kind == ISP_EVAL_HTML_KIND_IMAGE_RUN) {
        sink_crops_section(state);
        if (sink->failed) {
            return;
        }
    }
    sink_missing_evidence_section(state);
    sink_fields_section(state);
    sink_metrics_table(sink, state->report);
    sink_footer(sink);
    sink_lit(sink, "</main>\n</body>\n</html>\n");
}

/* ------------------------------------------------------------------------- */
/* Public API                                                                */
/* ------------------------------------------------------------------------- */

static isp_eval_status render_fail(isp_eval_error *err, isp_eval_status status, const char *message)
{
    return isp_eval_error_set(err, status, message);
}

static isp_eval_status validate_render_args(const isp_eval_html_report *report, const isp_eval_html_images *images)
{
    if (report == NULL) {
        return ISP_EVAL_ERR_INVALID_ARG;
    }
    if (report->kind != ISP_EVAL_HTML_KIND_IMAGE_RUN && report->kind != ISP_EVAL_HTML_KIND_TRACE) {
        return ISP_EVAL_ERR_INVALID_ARG;
    }
    if (report->metric_count > (size_t)ISP_EVAL_HTML_MAX_METRICS ||
        report->crop_count > (size_t)ISP_EVAL_HTML_MAX_CROPS ||
        report->crop_error_count > (size_t)ISP_EVAL_HTML_MAX_CROP_ERRORS ||
        report->reference_count > (size_t)ISP_EVAL_HTML_MAX_REFERENCES) {
        return ISP_EVAL_ERR_INVALID_ARG;
    }
    if (images != NULL) {
        if (images->roi_count > (size_t)ISP_EVAL_HTML_MAX_CROPS) {
            return ISP_EVAL_ERR_INVALID_ARG;
        }
        if (images->roi_count > 0u && images->rois == NULL) {
            return ISP_EVAL_ERR_INVALID_ARG;
        }
    }
    return ISP_EVAL_OK;
}

static isp_eval_status render_validate_or_error(const isp_eval_html_report *report, const isp_eval_html_images *images,
                                                isp_eval_error *err)
{
    isp_eval_status status;
    const char *message = "invalid argument for HTML report rendering";

    if (report == NULL) {
        return render_fail(err, ISP_EVAL_ERR_INVALID_ARG, "report is null");
    }
    if (report->kind != ISP_EVAL_HTML_KIND_IMAGE_RUN && report->kind != ISP_EVAL_HTML_KIND_TRACE) {
        return render_fail(err, ISP_EVAL_ERR_INVALID_ARG, "unsupported report kind");
    }
    if (report->metric_count > (size_t)ISP_EVAL_HTML_MAX_METRICS ||
        report->crop_count > (size_t)ISP_EVAL_HTML_MAX_CROPS ||
        report->crop_error_count > (size_t)ISP_EVAL_HTML_MAX_CROP_ERRORS ||
        report->reference_count > (size_t)ISP_EVAL_HTML_MAX_REFERENCES) {
        return render_fail(err, ISP_EVAL_ERR_INVALID_ARG, "report collection count exceeds maximum");
    }
    if (images != NULL) {
        if (images->roi_count > (size_t)ISP_EVAL_HTML_MAX_CROPS) {
            return render_fail(err, ISP_EVAL_ERR_INVALID_ARG, "images roi_count exceeds maximum");
        }
        if (images->roi_count > 0u && images->rois == NULL) {
            return render_fail(err, ISP_EVAL_ERR_INVALID_ARG, "images rois is null");
        }
    }
    status = validate_render_args(report, images);
    if (status != ISP_EVAL_OK) {
        return render_fail(err, status, message);
    }
    return ISP_EVAL_OK;
}

static isp_eval_status sink_error_status(const html_sink *sink, isp_eval_error *err)
{
    const char *message = sink->error_message[0] != '\0' ? sink->error_message : "cannot render HTML output";
    isp_eval_status status = sink->error_status != ISP_EVAL_OK ? sink->error_status : ISP_EVAL_ERR_INTERNAL;

    return render_fail(err, status, message);
}

isp_eval_status isp_eval_html_render(const isp_eval_html_report *report, const isp_eval_html_images *images,
                                     char **out_html, size_t *out_size, isp_eval_error *err)
{
    isp_eval_status status;
    html_sink sink;
    render_state state;

    if (out_html == NULL) {
        return render_fail(err, ISP_EVAL_ERR_INVALID_ARG, "out_html is null");
    }
    *out_html = NULL;
    if (out_size != NULL) {
        *out_size = 0u;
    }
    status = render_validate_or_error(report, images, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }

    memset(&state, 0, sizeof(state));
    state.report = report;
    state.images = images;
    sink_init_mem(&sink, (size_t)ISP_EVAL_HTML_MAX_OUTPUT_BYTES);
    state.sink = &sink;
    render_document(&state);
    if (sink.failed) {
        free(sink.mem);
        return sink_error_status(&sink, err);
    }
    if (sink.mem == NULL) {
        /* Defensive: the page always writes content, but keep the contract. */
        sink.mem = (char *)malloc(1u);
        if (sink.mem == NULL) {
            return render_fail(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory rendering HTML");
        }
        sink.mem[0] = '\0';
        sink.len = 0u;
    }
    *out_html = sink.mem;
    if (out_size != NULL) {
        *out_size = sink.len;
    }
    return ISP_EVAL_OK;
}

void isp_eval_html_free(char *text)
{
    free(text);
}

typedef enum path_probe_kind {
    PATH_PROBE_MISSING = 0,
    PATH_PROBE_DIR = 1,
    PATH_PROBE_FILE = 2
} path_probe_kind;

static path_probe_kind probe_output_path(const char *path, int *stat_errno)
{
#ifdef _WIN32
    struct _stat st;
    if (_stat(path, &st) != 0) {
        if (stat_errno != NULL) {
            *stat_errno = errno;
        }
        return PATH_PROBE_MISSING;
    }
    if (stat_errno != NULL) {
        *stat_errno = 0;
    }
    return (st.st_mode & _S_IFDIR) != 0 ? PATH_PROBE_DIR : PATH_PROBE_FILE;
#else
    struct stat st;
    if (stat(path, &st) != 0) {
        if (stat_errno != NULL) {
            *stat_errno = errno;
        }
        return PATH_PROBE_MISSING;
    }
    if (stat_errno != NULL) {
        *stat_errno = 0;
    }
    return S_ISDIR(st.st_mode) ? PATH_PROBE_DIR : PATH_PROBE_FILE;
#endif
}

isp_eval_status isp_eval_html_write_file(const isp_eval_html_report *report, const isp_eval_html_images *images,
                                         const char *out_path, isp_eval_error *err)
{
    isp_eval_status status;
    size_t path_len;
    int stat_errno = 0;
    path_probe_kind probe;
    FILE *fp = NULL;
    html_sink sink;
    render_state state;
    bool close_failed = false;

    if (out_path == NULL || out_path[0] == '\0') {
        return render_fail(err, ISP_EVAL_ERR_INVALID_ARG, "output HTML path is required");
    }
    path_len = strlen(out_path);
    if (path_len >= (size_t)ISP_EVAL_PATH_MAX) {
        return render_fail(err, ISP_EVAL_ERR_INVALID_ARG, "output HTML path is too long");
    }
    if (out_path[path_len - 1u] == '/' || out_path[path_len - 1u] == '\\') {
        return render_fail(err, ISP_EVAL_ERR_IO, "output HTML path must be a file path, not a directory");
    }
    status = render_validate_or_error(report, images, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }
    probe = probe_output_path(out_path, &stat_errno);
    if (probe == PATH_PROBE_DIR) {
        return render_fail(err, ISP_EVAL_ERR_IO, "output HTML path is an existing directory");
    }
    if (probe == PATH_PROBE_FILE) {
        return render_fail(err, ISP_EVAL_ERR_IO,
                           "refusing to overwrite existing output file (output HTML must be a new file)");
    }
    if (stat_errno != 0 && stat_errno != ENOENT) {
        return render_fail(err, ISP_EVAL_ERR_IO, "cannot inspect output HTML path");
    }
    fp = fopen(out_path, "wb");
    if (fp == NULL) {
        return render_fail(err, ISP_EVAL_ERR_IO, "cannot create output HTML file (parent directory must exist)");
    }

    memset(&state, 0, sizeof(state));
    state.report = report;
    state.images = images;
    sink_init_file(&sink, fp, (size_t)ISP_EVAL_HTML_MAX_OUTPUT_BYTES);
    state.sink = &sink;
    render_document(&state);
    if (fclose(fp) != 0) {
        close_failed = true;
    }
    fp = NULL;
    if (close_failed && !sink.failed) {
        sink_fail(&sink, ISP_EVAL_ERR_IO, "cannot close output HTML file");
    }
    if (sink.failed) {
        (void)remove(out_path);
        return sink_error_status(&sink, err);
    }
    return ISP_EVAL_OK;
}
