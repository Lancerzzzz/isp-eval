#include "qa_html_check.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------------- */
/* Display label mappings (frozen contract)                                  */
/* ------------------------------------------------------------------------- */

const char *qa_zh_verdict(const char *value)
{
    if (value == NULL) { return "未知状态"; }
    if (strcmp(value, "improved") == 0) { return "改善"; }
    if (strcmp(value, "improved_with_cost") == 0) { return "有代价改善"; }
    if (strcmp(value, "no_significant_change") == 0) { return "无显著变化"; }
    if (strcmp(value, "worse") == 0) { return "变差"; }
    if (strcmp(value, "unverified") == 0) { return "未验证"; }
    return "未知状态";
}

const char *qa_zh_log_format(const char *value)
{
    if (value == NULL) { return "未知状态"; }
    if (strcmp(value, "valid") == 0) { return "有效"; }
    if (strcmp(value, "invalid") == 0) { return "无效"; }
    if (strcmp(value, "unverified") == 0) { return "未验证"; }
    return "未知状态";
}

const char *qa_zh_controlled(const char *value)
{
    if (value == NULL) { return "未知状态"; }
    if (strcmp(value, "improved") == 0) { return "改善"; }
    if (strcmp(value, "no_significant_change") == 0) { return "无显著变化"; }
    if (strcmp(value, "worse") == 0) { return "变差"; }
    if (strcmp(value, "unverified") == 0) { return "未验证"; }
    return "未知状态";
}

const char *qa_zh_hardware(const char *value)
{
    if (value == NULL) { return "未知状态"; }
    if (strcmp(value, "confirmed") == 0) { return "日志证据一致"; }
    if (strcmp(value, "not_confirmed") == 0) { return "未确认"; }
    if (strcmp(value, "contradicted") == 0) { return "存在矛盾"; }
    if (strcmp(value, "unverified") == 0) { return "未验证"; }
    return "未知状态";
}

const char *qa_zh_side_effect(const char *value)
{
    if (value == NULL) { return "未知状态"; }
    if (strcmp(value, "clean") == 0) { return "无代价（已测）"; }
    if (strcmp(value, "cost") == 0) { return "有代价"; }
    if (strcmp(value, "unmeasured") == 0) { return "未测量"; }
    return "未知状态";
}

const char *qa_zh_role(const char *value)
{
    if (value == NULL) { return "其他"; }
    if (strcmp(value, "target") == 0) { return "目标"; }
    if (strcmp(value, "side_effect") == 0) { return "副作用/代价"; }
    return "其他";
}

const char *qa_zh_direction(const char *value)
{
    if (value == NULL) { return "未知方向"; }
    if (strcmp(value, "higher_is_better") == 0) { return "越高越好"; }
    if (strcmp(value, "lower_is_better") == 0) { return "越低越好"; }
    if (strcmp(value, "none") == 0) { return "仅信息（不定方向）"; }
    return "未知方向";
}

static const char *qa_verdict_class(const char *value)
{
    if (value != NULL && strcmp(value, "improved") == 0) { return "st-good"; }
    if (value != NULL && strcmp(value, "improved_with_cost") == 0) { return "st-warn"; }
    if (value != NULL && strcmp(value, "no_significant_change") == 0) { return "st-neutral"; }
    if (value != NULL && strcmp(value, "worse") == 0) { return "st-bad"; }
    return "st-unknown";
}

static const char *qa_log_format_class(const char *value)
{
    if (value != NULL && strcmp(value, "valid") == 0) { return "st-good"; }
    if (value != NULL && strcmp(value, "invalid") == 0) { return "st-bad"; }
    return "st-unknown";
}

static const char *qa_controlled_class(const char *value)
{
    if (value != NULL && strcmp(value, "improved") == 0) { return "st-good"; }
    if (value != NULL && strcmp(value, "no_significant_change") == 0) { return "st-neutral"; }
    if (value != NULL && strcmp(value, "worse") == 0) { return "st-bad"; }
    return "st-unknown";
}

static const char *qa_hardware_class(const char *value)
{
    if (value != NULL && strcmp(value, "confirmed") == 0) { return "st-info"; }
    if (value != NULL && (strcmp(value, "not_confirmed") == 0 || strcmp(value, "contradicted") == 0)) {
        return "st-bad";
    }
    return "st-unknown";
}

static const char *qa_side_effect_class(const char *value)
{
    if (value != NULL && strcmp(value, "clean") == 0) { return "st-good"; }
    if (value != NULL && strcmp(value, "cost") == 0) { return "st-bad"; }
    return "st-unknown";
}

static const char *qa_dash(const char *value)
{
    return (value == NULL || value[0] == '\0') ? "—" : value;
}

/* ------------------------------------------------------------------------- */
/* Small helpers                                                             */
/* ------------------------------------------------------------------------- */

static int qa_contains_ci(const char *hay, size_t len, const char *needle)
{
    size_t nlen = strlen(needle);
    size_t i;
    size_t j;

    if (nlen == 0u || hay == NULL || nlen > len) {
        return 0;
    }
    for (i = 0u; i + nlen <= len; ++i) {
        for (j = 0u; j < nlen; ++j) {
            unsigned char a = (unsigned char)hay[i + j];
            unsigned char b = (unsigned char)needle[j];
            if (a >= 'A' && a <= 'Z') { a = (unsigned char)(a - 'A' + 'a'); }
            if (b >= 'A' && b <= 'Z') { b = (unsigned char)(b - 'A' + 'a'); }
            if (a != b) {
                break;
            }
        }
        if (j == nlen) {
            return 1;
        }
    }
    return 0;
}

static void qa_check_contains(qa_ctx *ctx, const char *hay, const char *needle, const char *what)
{
    QA_CHECK(ctx, hay != NULL && needle != NULL && strstr(hay, needle) != NULL, "%s: missing [%.180s]", what, needle);
}

static void qa_check_pattern(qa_ctx *ctx, const char *hay, const char *prefix, const char *value,
                             const char *suffix, const char *what)
{
    qa_buf pattern;
    int ok;

    qa_buf_init(&pattern);
    (void)qa_buf_append_cstr(&pattern, prefix);
    qa_html_escape(qa_dash(value), &pattern);
    (void)qa_buf_append_cstr(&pattern, suffix);
    ok = pattern.data != NULL && hay != NULL && strstr(hay, pattern.data) != NULL;
    QA_CHECK(ctx, ok, "%s: missing escaped pattern [%.200s]", what, pattern.data != NULL ? pattern.data : "");
    qa_buf_free(&pattern);
}

static void qa_check_escaped_contains(qa_ctx *ctx, const char *hay, const char *value, const char *what)
{
    qa_buf escaped;
    int ok;

    qa_buf_init(&escaped);
    qa_html_escape(qa_dash(value), &escaped);
    ok = escaped.data != NULL && hay != NULL && strstr(hay, escaped.data) != NULL;
    QA_CHECK(ctx, ok, "%s: missing escaped text [%.180s]", what,
             escaped.data != NULL ? escaped.data : "");
    qa_buf_free(&escaped);
}

static int qa_extract_text(const char *html, size_t len, const char *start, const char *end, size_t from,
                           qa_buf *out)
{
    qa_buf raw;
    int rc;

    qa_buf_init(&raw);
    if (qa_html_extract_between(html, len, start, end, from, &raw, NULL) != 0) {
        qa_buf_free(&raw);
        return -1;
    }
    rc = qa_html_strip_tags(raw.data != NULL ? raw.data : "", raw.len, out);
    qa_buf_free(&raw);
    if (rc == 0 && out->data != NULL) {
        qa_trim_inplace(out->data);
        out->len = strlen(out->data);
    }
    return rc;
}

static int qa_extract_unescaped(const char *frag, size_t len, qa_buf *out)
{
    qa_buf raw;
    int rc;

    qa_buf_init(&raw);
    if (qa_html_strip_tags(frag, len, &raw) != 0) {
        qa_buf_free(&raw);
        return -1;
    }
    rc = qa_html_unescape(raw.data != NULL ? raw.data : "", raw.len, out);
    qa_buf_free(&raw);
    if (rc == 0 && out->data != NULL) {
        qa_trim_inplace(out->data);
        out->len = strlen(out->data);
    }
    return rc;
}

/* ------------------------------------------------------------------------- */
/* Tag / attribute scanner and document security checks                      */
/* ------------------------------------------------------------------------- */

typedef struct qa_attr {
    char name[40];
    const char *value;
    size_t value_len;
    int has_value;
} qa_attr;

static int qa_is_ws(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

static int qa_is_name_char(char c)
{
    unsigned char u = (unsigned char)c;
    return isalnum(u) || c == '-' || c == '_' || c == ':';
}

static void qa_copy_lower(const char *src, size_t len, char *dst, size_t cap)
{
    size_t i;
    size_t n = len < cap - 1u ? len : cap - 1u;

    for (i = 0u; i < n; ++i) {
        unsigned char c = (unsigned char)src[i];
        dst[i] = (char)(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
    }
    dst[n] = '\0';
}

static int qa_parse_tag(const char *html, size_t len, size_t start, char *name, size_t name_cap,
                        qa_attr *attrs, size_t attr_cap, size_t *attr_count, size_t *tag_end,
                        qa_ctx *ctx)
{
    size_t i = start + 1u;
    size_t ns;
    size_t nattr = 0u;
    char uname[40];

    while (i < len && qa_is_ws(html[i])) {
        ++i;
    }
    if (i < len && (html[i] == '/' || html[i] == '!' || html[i] == '?')) {
        while (i < len && html[i] != '>') {
            ++i;
        }
        *tag_end = i < len ? i + 1u : len;
        name[0] = '\0';
        *attr_count = 0u;
        return 0;
    }
    ns = i;
    while (i < len && qa_is_name_char(html[i])) {
        ++i;
    }
    if (i == ns) {
        return -1;
    }
    qa_copy_lower(html + ns, i - ns, name, name_cap);
    qa_copy_lower(html + ns, i - ns, uname, sizeof(uname));
    while (i < len) {
        size_t as;
        size_t al;
        qa_attr *a;
        while (i < len && qa_is_ws(html[i])) {
            ++i;
        }
        if (i >= len) {
            return -1;
        }
        if (html[i] == '>') {
            ++i;
            *tag_end = i;
            *attr_count = nattr;
            return 0;
        }
        if (html[i] == '/') {
            ++i;
            continue;
        }
        as = i;
        while (i < len && !qa_is_ws(html[i]) && html[i] != '=' && html[i] != '>' && html[i] != '/') {
            ++i;
        }
        if (i == as) {
            ++i;
            continue;
        }
        al = i - as;
        while (i < len && qa_is_ws(html[i])) {
            ++i;
        }
        if (nattr >= attr_cap) {
            QA_CHECK(ctx, 0, "tag <%s> has too many attributes", uname);
            return -1;
        }
        a = &attrs[nattr];
        memset(a, 0, sizeof(*a));
        qa_copy_lower(html + as, al, a->name, sizeof(a->name));
        if (i < len && html[i] == '=') {
            size_t vs;
            size_t vl;
            ++i;
            while (i < len && qa_is_ws(html[i])) {
                ++i;
            }
            if (i >= len) {
                return -1;
            }
            if (html[i] == '"' || html[i] == '\'') {
                char quote = html[i++];
                vs = i;
                while (i < len && html[i] != quote) {
                    ++i;
                }
                if (i >= len) {
                    QA_CHECK(ctx, 0, "tag <%s> has unterminated attribute %s", uname, a->name);
                    return -1;
                }
                vl = i - vs;
                ++i;
            } else {
                vs = i;
                while (i < len && !qa_is_ws(html[i]) && html[i] != '>') {
                    ++i;
                }
                vl = i - vs;
            }
            a->value = html + vs;
            a->value_len = vl;
            a->has_value = 1;
        }
        ++nattr;
    }
    return -1;
}

static int qa_attr_eq(const qa_attr *a, const char *text)
{
    size_t n = strlen(text);
    return a != NULL && a->has_value && a->value_len == n && memcmp(a->value, text, n) == 0;
}

static const qa_attr *qa_find_attr(const qa_attr *attrs, size_t count, const char *name)
{
    size_t i;

    for (i = 0u; i < count; ++i) {
        if (strcmp(attrs[i].name, name) == 0) {
            return &attrs[i];
        }
    }
    return NULL;
}

static int qa_parse_uint_attr(const qa_attr *a, unsigned int *value)
{
    size_t i;
    unsigned long long acc = 0u;

    if (a == NULL || !a->has_value || a->value_len == 0u) {
        return 0;
    }
    for (i = 0u; i < a->value_len; ++i) {
        char c = a->value[i];
        if (c < '0' || c > '9') {
            return 0;
        }
        acc = acc * 10u + (unsigned long long)(c - '0');
        if (acc > 0xFFFFFFFFull) {
            return 0;
        }
    }
    *value = (unsigned int)acc;
    return 1;
}

static int qa_is_forbidden_tag(const char *name)
{
    static const char *const bad[] = {
        "script", "link", "iframe", "object", "embed", "form", "base", "a", "area", "map",
        "svg", "math", "template", "noscript", "frame", "frameset", "applet", "audio", "video",
        "source", "track", "canvas", "picture", "portal", "style2"
    };
    size_t i;

    for (i = 0u; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        if (strcmp(name, bad[i]) == 0) {
            return 1;
        }
    }
    return 0;
}

static int qa_is_dangerous_attr(const char *name)
{
    if (strncmp(name, "on", 2u) == 0 && name[2] != '\0') {
        return 1;
    }
    if (strcmp(name, "style") == 0 || strcmp(name, "href") == 0 || strcmp(name, "srcset") == 0 ||
        strcmp(name, "action") == 0 || strcmp(name, "formaction") == 0 || strcmp(name, "background") == 0 ||
        strcmp(name, "poster") == 0 || strcmp(name, "srcdoc") == 0 || strcmp(name, "xlink:href") == 0 ||
        strcmp(name, "form") == 0) {
        return 1;
    }
    return 0;
}

static int qa_scan_markup(qa_ctx *ctx, const char *html, size_t len, size_t *img_count_out,
                          size_t *img_bytes_out)
{
    size_t i = 0u;
    size_t img_count = 0u;
    size_t total_img_bytes = 0u;
    int rc = 0;

    while (i < len) {
        const char *lt = (const char *)memchr(html + i, '<', len - i);
        char name[40];
        qa_attr attrs[24];
        size_t attr_count = 0u;
        size_t tag_end = 0u;
        size_t p;

        if (lt == NULL) {
            break;
        }
        i = (size_t)(lt - html);
        if (i + 1u >= len) {
            break;
        }
        if (html[i + 1u] == '!') {
            size_t j = i + 2u;
            if (j + 1u < len && html[j] == '-' && html[j + 1u] == '-') {
                while (j + 2u < len && !(html[j] == '-' && html[j + 1u] == '-' && html[j + 2u] == '>')) {
                    ++j;
                }
                if (j + 2u >= len) {
                    QA_CHECK(ctx, 0, "unterminated comment at byte %lu", (unsigned long)i);
                    rc = -1;
                    break;
                }
                i = j + 3u;
            } else {
                while (j < len && html[j] != '>') {
                    ++j;
                }
                if (j >= len) {
                    QA_CHECK(ctx, 0, "unterminated markup declaration at byte %lu", (unsigned long)i);
                    rc = -1;
                    break;
                }
                i = j + 1u;
            }
            continue;
        }
        if (html[i + 1u] == '/') {
            size_t j = i + 2u;
            while (j < len && html[j] != '>') {
                ++j;
            }
            if (j >= len) {
                QA_CHECK(ctx, 0, "unterminated closing tag at byte %lu", (unsigned long)i);
                rc = -1;
                break;
            }
            i = j + 1u;
            continue;
        }
        if (qa_parse_tag(html, len, i, name, sizeof(name), attrs, 24u, &attr_count, &tag_end, ctx) != 0) {
            QA_CHECK(ctx, 0, "malformed tag at byte %lu", (unsigned long)i);
            rc = -1;
            break;
        }
        if (name[0] == '\0') {
            i = tag_end;
            continue;
        }
        if (qa_is_forbidden_tag(name)) {
            QA_CHECK(ctx, 0, "forbidden tag <%s> at byte %lu", name, (unsigned long)i);
            rc = -1;
            break;
        }
        if (strcmp(name, "style") == 0) {
            const char *close = NULL;
            size_t close_pos = 0u;
            size_t q;
            if (attr_count != 0u) {
                QA_CHECK(ctx, 0, "<style> must not carry attributes");
            }
            for (q = tag_end; q + 8u <= len; ++q) {
                if (memcmp(html + q, "</style>", 8u) == 0) {
                    close = html + q;
                    close_pos = q;
                    break;
                }
            }
            if (close == NULL) {
                QA_CHECK(ctx, 0, "unterminated <style> block");
                rc = -1;
                break;
            }
            {
                qa_buf css;
                qa_buf_init(&css);
                (void)qa_buf_append(&css, html + tag_end, close_pos - tag_end);
                if (css.data != NULL) {
                    QA_CHECK(ctx, strstr(css.data, "@import") == NULL, "CSS contains @import");
                    QA_CHECK(ctx, strstr(css.data, "url(") == NULL, "CSS contains url()");
                    QA_CHECK(ctx, strstr(css.data, "http://") == NULL && strstr(css.data, "https://") == NULL,
                             "CSS contains network URL");
                    QA_CHECK(ctx, strstr(css.data, "expression(") == NULL, "CSS contains expression()");
                    QA_CHECK(ctx, strstr(css.data, "<") == NULL, "CSS contains raw '<'");
                }
                qa_buf_free(&css);
            }
            i = close_pos + 8u;
            continue;
        }
        if (strcmp(name, "meta") == 0) {
            const qa_attr *http_equiv = qa_find_attr(attrs, attr_count, "http-equiv");
            for (p = 0u; p < attr_count; ++p) {
                if (qa_is_dangerous_attr(attrs[p].name)) {
                    QA_CHECK(ctx, 0, "meta has forbidden attribute %s", attrs[p].name);
                    rc = -1;
                }
            }
            if (http_equiv != NULL) {
                QA_CHECK(ctx, qa_attr_eq(http_equiv, "Content-Security-Policy"),
                         "meta http-equiv must only be Content-Security-Policy");
            }
            i = tag_end;
            continue;
        }
        if (strcmp(name, "img") == 0) {
            const qa_attr *src = qa_find_attr(attrs, attr_count, "src");
            const qa_attr *w = qa_find_attr(attrs, attr_count, "width");
            const qa_attr *h = qa_find_attr(attrs, attr_count, "height");
            const qa_attr *alt = qa_find_attr(attrs, attr_count, "alt");
            unsigned int wa = 0u;
            unsigned int ha = 0u;
            qa_image_info info;
            for (p = 0u; p < attr_count; ++p) {
                if (qa_is_dangerous_attr(attrs[p].name) || strcmp(attrs[p].name, "src") == 0 ||
                    strcmp(attrs[p].name, "width") == 0 || strcmp(attrs[p].name, "height") == 0 ||
                    strcmp(attrs[p].name, "alt") == 0 || strcmp(attrs[p].name, "class") == 0) {
                    continue;
                }
                QA_CHECK(ctx, 0, "img has unexpected attribute %s", attrs[p].name);
            }
            QA_CHECK(ctx, src != NULL && src->has_value, "img missing src attribute");
            QA_CHECK(ctx, qa_parse_uint_attr(w, &wa) && wa > 0u, "img width attribute invalid");
            QA_CHECK(ctx, qa_parse_uint_attr(h, &ha) && ha > 0u, "img height attribute invalid");
            QA_CHECK(ctx, alt != NULL && alt->has_value && alt->value_len > 4u &&
                     memcmp(alt->value, "ROI ", 4u) == 0, "img alt must start with ROI");
            if (src != NULL && src->has_value) {
                QA_CHECK(ctx, qa_validate_data_uri(src->value, src->value_len, &info) == 1,
                         "img data URI rejected or unsupported (len=%lu)", (unsigned long)src->value_len);
                if (info.ok) {
                    QA_CHECK(ctx, info.width == wa && info.height == ha,
                             "img data URI dimensions %ux%u != attr %ux%u", info.width, info.height, wa, ha);
                }
                QA_CHECK(ctx, src->value_len <= 16777216u, "img data URI exceeds 16MiB limit");
                total_img_bytes += src->value_len;
                QA_CHECK(ctx, total_img_bytes <= 33554432u, "total embedded image bytes exceed 32MiB limit");
                ++img_count;
            }
            i = tag_end;
            continue;
        }
        for (p = 0u; p < attr_count; ++p) {
            if (qa_is_dangerous_attr(attrs[p].name)) {
                QA_CHECK(ctx, 0, "tag <%s> has forbidden attribute %s", name, attrs[p].name);
                rc = -1;
            }
            if (strcmp(attrs[p].name, "src") == 0) {
                QA_CHECK(ctx, 0, "non-img tag <%s> has src attribute", name);
                rc = -1;
            }
        }
        if (strcmp(name, "input") == 0) {
            const qa_attr *type = qa_find_attr(attrs, attr_count, "type");
            QA_CHECK(ctx, type != NULL && qa_attr_eq(type, "checkbox"), "input must be type=checkbox");
        }
        if (rc != 0) {
            break;
        }
        i = tag_end;
    }
    if (img_count_out != NULL) {
        *img_count_out = img_count;
    }
    if (img_bytes_out != NULL) {
        *img_bytes_out = total_img_bytes;
    }
    return rc;
}

static int qa_has_date_or_time_pattern(const char *html, size_t len)
{
    size_t i;

    for (i = 0u; i + 10u <= len; ++i) {
        if (isdigit((unsigned char)html[i]) && isdigit((unsigned char)html[i + 1u]) &&
            isdigit((unsigned char)html[i + 2u]) && isdigit((unsigned char)html[i + 3u]) &&
            html[i + 4u] == '-' && isdigit((unsigned char)html[i + 5u]) &&
            isdigit((unsigned char)html[i + 6u]) && html[i + 7u] == '-' &&
            isdigit((unsigned char)html[i + 8u]) && isdigit((unsigned char)html[i + 9u])) {
            return 1;
        }
    }
    for (i = 0u; i + 8u <= len; ++i) {
        if (isdigit((unsigned char)html[i]) && isdigit((unsigned char)html[i + 1u]) && html[i + 2u] == ':' &&
            isdigit((unsigned char)html[i + 3u]) && isdigit((unsigned char)html[i + 4u]) && html[i + 5u] == ':' &&
            isdigit((unsigned char)html[i + 6u]) && isdigit((unsigned char)html[i + 7u])) {
            return 1;
        }
    }
    return 0;
}

static void qa_check_document_internal(qa_ctx *ctx, const char *html, size_t len,
                                       const char *const *forbidden_paths, size_t forbidden_count,
                                       size_t *img_count_out, size_t *img_bytes_out)
{
    size_t i;
    static const char *const k_css_needles[] = {
        "@media (prefers-color-scheme:dark)",
        "@media (max-width:640px)",
        "@media print",
        "image-rendering:pixelated",
        ".table-wrap{overflow-x:auto",
        "overflow-wrap:anywhere",
        "details.fold",
        ".orig-toggle:checked",
        "grid-template-columns:1fr"
    };

    QA_CHECK(ctx, html != NULL && len > 0u, "HTML is empty");
    if (html == NULL) {
        return;
    }
    QA_CHECK(ctx, !qa_contains_byte(html, len, 0x00u), "HTML contains NUL byte");
    QA_CHECK(ctx, !qa_text_has_control(html, len), "HTML contains raw control characters");
    QA_CHECK(ctx, qa_utf8_valid((const unsigned char *)html, len), "HTML is not valid UTF-8");
    {
        static const char k_doctype[] = "<!DOCTYPE html>\n<html lang=\"zh-CN\">";
        size_t dlen = strlen(k_doctype);
        QA_CHECK(ctx, len >= dlen && memcmp(html, k_doctype, dlen) == 0,
                 "HTML must start with <!DOCTYPE html> and lang=zh-CN");
    }
    qa_check_contains(ctx, html, "<head>", "document head");
    qa_check_contains(ctx, html, "<meta charset=\"utf-8\">", "meta charset");
    qa_check_contains(ctx, html, "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">",
                      "viewport meta");
    qa_check_contains(ctx, html, "<meta name=\"color-scheme\" content=\"light dark\">", "color-scheme meta");
    qa_check_contains(ctx, html, "<meta name=\"referrer\" content=\"no-referrer\">", "referrer meta");
    qa_check_contains(ctx, html,
                      "<meta http-equiv=\"Content-Security-Policy\" content=\"default-src 'none'; img-src data:; "
                      "style-src 'unsafe-inline'; base-uri 'none'; form-action 'none'\">",
                      "CSP meta");
    QA_CHECK(ctx, qa_count_substr(html, "<style>") == 1u && qa_count_substr(html, "</style>") == 1u,
             "HTML must contain exactly one inline <style> block");
    QA_CHECK(ctx, qa_count_substr(html, "<script") == 0u, "HTML contains raw <script");
    QA_CHECK(ctx, qa_count_substr(html, "<!--") == 0u, "HTML contains comments");
    QA_CHECK(ctx, !qa_contains_ci(html, len, "javascript:"), "HTML contains javascript: URI");
    QA_CHECK(ctx, len >= 8u && memcmp(html + len - 8u, "</html>\n", 8u) == 0, "HTML must end with </html>\\n");
    for (i = 0u; i < sizeof(k_css_needles) / sizeof(k_css_needles[0]); ++i) {
        qa_check_contains(ctx, html, k_css_needles[i], "CSS contract");
    }
    qa_check_contains(ctx, html, "完整指标表（", "metrics table marker");
    qa_check_contains(ctx, html, "<details class=\"fold\" open><summary>报告原始字段</summary>",
                      "raw fields details");
    qa_check_contains(ctx, html, "离线单文件", "offline single-file footer");
    qa_check_contains(ctx, html, "无 JavaScript", "no-JavaScript footer");
    qa_check_contains(ctx, html, "无外链", "no-external-link footer");
    qa_check_contains(ctx, html, "无网络请求", "no-network footer");
    qa_check_contains(ctx, html, "不读取清单", "input boundary footer");
    qa_check_contains(ctx, html, "不重算指标", "no-recompute footer");
    QA_CHECK(ctx, strstr(html, "通过") == NULL, "HTML must not use '通过' as a conclusion label");
    QA_CHECK(ctx, !qa_has_date_or_time_pattern(html, len), "HTML contains a date/time timestamp");
    for (i = 0u; i < forbidden_count; ++i) {
        if (forbidden_paths[i] != NULL && forbidden_paths[i][0] != '\0') {
            QA_CHECK(ctx, strstr(html, forbidden_paths[i]) == NULL,
                     "HTML leaks local path [%s]", forbidden_paths[i]);
        }
    }
    QA_CHECK(ctx, strstr(html, "file://") == NULL, "HTML contains file:// URI");
    QA_CHECK(ctx, strstr(html, ":\\") == NULL, "HTML contains Windows drive absolute path");
    QA_CHECK(ctx, strstr(html, ":/") == NULL, "HTML contains absolute scheme/path sequence");
    (void)qa_scan_markup(ctx, html, len, img_count_out, img_bytes_out);
}

int qa_html_check_document(qa_ctx *ctx, const char *html, size_t len, const char *const *forbidden_paths,
                           size_t forbidden_count)
{
    qa_check_document_internal(ctx, html, len, forbidden_paths, forbidden_count, NULL, NULL);
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Generic HTML table row iterator                                           */
/* ------------------------------------------------------------------------- */

typedef struct qa_html_row {
    char cells[16][QA_REPORT_TEXT_MAX];
    size_t cell_count;
} qa_html_row;

typedef struct qa_row_iter {
    const char *p;
    const char *end;
} qa_row_iter;

static void qa_row_iter_init(qa_row_iter *it, const char *start, const char *end)
{
    it->p = start;
    it->end = end;
}

static int qa_row_next(qa_row_iter *it, qa_html_row *row)
{
    const char *row_start;
    const char *row_gt;
    const char *row_end;
    const char *p;

    row->cell_count = 0u;
    row_start = strstr(it->p, "<tr");
    while (row_start != NULL && row_start < it->end &&
           !(row_start + 3u < it->end && (row_start[3] == '>' || qa_is_ws(row_start[3])))) {
        row_start = strstr(row_start + 3u, "<tr");
    }
    if (row_start == NULL || row_start >= it->end) {
        return 0;
    }
    row_gt = strchr(row_start, '>');
    if (row_gt == NULL || row_gt >= it->end) {
        return -1;
    }
    row_end = strstr(row_gt + 1u, "</tr>");
    if (row_end == NULL || row_end > it->end) {
        return -1;
    }
    p = row_gt + 1u;
    while (p < row_end) {
        const char *cell_tag = NULL;
        int is_th = 0;
        const char *cell_gt;
        const char *cell_end = NULL;
        qa_buf decoded;
        const char *scan;
        scan = p;
        while (scan < row_end) {
            const char *td = strstr(scan, "<td");
            const char *th = strstr(scan, "<th");
            const char *cand = NULL;
            if (td != NULL && td < row_end && (td + 3u < row_end && (td[3] == '>' || qa_is_ws(td[3])))) {
                cand = td;
                is_th = 0;
            }
            if (th != NULL && th < row_end && (th + 3u < row_end && (th[3] == '>' || qa_is_ws(th[3])))) {
                if (cand == NULL || th < cand) {
                    cand = th;
                    is_th = 1;
                }
            }
            if (cand != NULL) {
                cell_tag = cand;
                break;
            }
            scan += 1u;
        }
        if (cell_tag == NULL) {
            break;
        }
        cell_gt = strchr(cell_tag, '>');
        if (cell_gt == NULL || cell_gt >= row_end) {
            return -1;
        }
        {
            const char *q = cell_gt + 1u;
            const char *close = strstr(q, is_th ? "</th>" : "</td>");
            if (close == NULL || close > row_end) {
                return -1;
            }
            cell_end = close;
        }
        if (row->cell_count >= 16u) {
            return -1;
        }
        qa_buf_init(&decoded);
        if (qa_extract_unescaped(cell_gt + 1u, (size_t)(cell_end - (cell_gt + 1u)), &decoded) != 0 ||
            decoded.data == NULL || strlen(decoded.data) >= QA_REPORT_TEXT_MAX) {
            qa_buf_free(&decoded);
            return -1;
        }
        memcpy(row->cells[row->cell_count], decoded.data, strlen(decoded.data) + 1u);
        row->cell_count++;
        qa_buf_free(&decoded);
        p = cell_end + (is_th ? 5u : 5u);
    }
    it->p = row_end + 5u;
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Report checks                                                             */
/* ------------------------------------------------------------------------- */

static const char *qa_header_key(const qa_report *rep, const char *key)
{
    const char *v = qa_report_key(rep, key);
    return v != NULL ? v : "";
}

static void qa_check_explanation(qa_ctx *ctx, const char *html, size_t len, const qa_report *rep)
{
    qa_buf actual;
    qa_buf expected;
    const qa_metric *target;
    const char *verdict;
    const char *reason;
    const char *side;
    const char *note;

    qa_buf_init(&actual);
    qa_buf_init(&expected);
    if (qa_extract_text(html, len, "<p class=\"explain\">", "</p>", 0u, &actual) != 0) {
        QA_CHECK(ctx, 0, "one-line explanation paragraph missing");
        qa_buf_free(&actual);
        qa_buf_free(&expected);
        return;
    }
    target = qa_report_first_target(rep);
    if (rep->kind == QA_HTML_KIND_IMAGE) {
        verdict = qa_header_key(rep, "verdict");
        reason = qa_header_key(rep, "verdict_reason");
        side = qa_header_key(rep, "side_effect");
        note = qa_header_key(rep, "side_effect_note");
        (void)note;
        (void)qa_buf_printf(&expected,
                            "一句话解读：结论为“%s（%s）”，原因：%s；",
                            qa_zh_verdict(verdict), qa_dash(verdict), qa_dash(reason));
        if (target != NULL) {
            if (target->valid) {
                (void)qa_buf_appendf(&expected,
                                     "主要目标指标 %s 从 %s 变为 %s %s（差量 %s，方向：%s）",
                                     target->id, qa_dash(target->a), qa_dash(target->b), qa_dash(target->unit),
                                     qa_dash(target->delta), qa_zh_direction(target->direction));
            } else {
                (void)qa_buf_appendf(&expected, "目标指标 %s 无效（%s）", target->id,
                                     qa_dash(target->invalid_reason));
            }
        } else {
            (void)qa_buf_append_cstr(&expected, "报告未提供目标指标");
        }
        (void)qa_buf_appendf(&expected, "；副作用为“%s（%s）”", qa_zh_side_effect(side), qa_dash(side));
    } else {
        const char *cab = qa_header_key(rep, "controlled_ab");
        const char *cab_reason = qa_header_key(rep, "controlled_ab_reason");
        const char *lf = qa_header_key(rep, "log_format");
        const char *hw = qa_header_key(rep, "hardware_evidence");
        const char *hw_reason = qa_header_key(rep, "hardware_evidence_reason");
        side = qa_header_key(rep, "side_effect");
        (void)qa_buf_printf(&expected,
                            "一句话解读：受控 A/B 为“%s（%s）”，原因：%s；日志格式%s（%s）；硬件证据%s（%s），原因：%s；代价%s（%s）",
                            qa_zh_controlled(cab), qa_dash(cab), qa_dash(cab_reason), qa_zh_log_format(lf),
                            qa_dash(lf), qa_zh_hardware(hw), qa_dash(hw), qa_dash(hw_reason),
                            qa_zh_side_effect(side), qa_dash(side));
        if (target != NULL) {
            (void)qa_buf_append_cstr(&expected, "；");
            if (target->valid) {
                (void)qa_buf_appendf(&expected,
                                     "主要目标指标 %s 从 %s 变为 %s %s（差量 %s，方向：%s）",
                                     target->id, qa_dash(target->a), qa_dash(target->b), qa_dash(target->unit),
                                     qa_dash(target->delta), qa_zh_direction(target->direction));
            } else {
                (void)qa_buf_appendf(&expected, "目标指标 %s 无效（%s）", target->id,
                                     qa_dash(target->invalid_reason));
            }
        } else {
            (void)qa_buf_append_cstr(&expected, "；报告未提供目标指标");
        }
    }
    if (strcmp(qa_header_key(rep, "provenance"), "synthetic_selfcheck") == 0) {
        (void)qa_buf_append_cstr(&expected, "；来源为合成自检（非真机）");
    }
    (void)qa_buf_append_cstr(&expected, "。");
    QA_CHECK(ctx, actual.data != NULL && expected.data != NULL && strcmp(actual.data, expected.data) == 0,
             "one-line explanation mismatch: expected [%s] got [%s]",
             expected.data != NULL ? expected.data : "", actual.data != NULL ? actual.data : "");
    qa_buf_free(&actual);
    qa_buf_free(&expected);
}

static int qa_extract_pill_class(const char *block, char *out, size_t cap)
{
    const char *p = strstr(block, "<span class=\"pill ");
    size_t n;

    if (p == NULL) {
        return 0;
    }
    p += strlen("<span class=\"pill ");
    n = 0u;
    while (p[n] != '\0' && p[n] != '"' && n + 1u < cap) {
        out[n] = p[n];
        ++n;
    }
    out[n] = '\0';
    return n > 0u;
}

static int qa_count_marker(const char *text, const char *marker)
{
    return (int)qa_count_substr(text, marker);
}

static void qa_check_result_cards(qa_ctx *ctx, const char *header, const qa_report *rep)
{
    struct {
        const char *label;
        const char *token;
        const char *zh;
        const char *klass;
    } expected[4];
    size_t expected_count = 0u;
    const char *p = header;
    size_t found = 0u;

    if (rep->kind == QA_HTML_KIND_IMAGE) {
        const char *verdict = qa_header_key(rep, "verdict");
        const char *side = qa_header_key(rep, "side_effect");
        const char *sw = qa_header_key(rep, "switch_confirmed");
        expected[0].label = "结论";
        expected[0].token = verdict;
        expected[0].zh = qa_zh_verdict(verdict);
        expected[0].klass = qa_verdict_class(verdict);
        expected[1].label = "副作用";
        expected[1].token = side;
        expected[1].zh = qa_zh_side_effect(side);
        expected[1].klass = qa_side_effect_class(side);
        expected[2].label = "开关确认";
        expected[2].token = sw;
        expected[2].zh = NULL;
        expected[2].klass = strcmp(sw, "yes") == 0 ? "st-good" : "st-warn";
        expected_count = 3u;
    } else {
        const char *lf = qa_header_key(rep, "log_format");
        const char *cab = qa_header_key(rep, "controlled_ab");
        const char *hw = qa_header_key(rep, "hardware_evidence");
        const char *side = qa_header_key(rep, "side_effect");
        expected[0].label = "日志格式 log_format";
        expected[0].token = lf;
        expected[0].zh = qa_zh_log_format(lf);
        expected[0].klass = qa_log_format_class(lf);
        expected[1].label = "受控 A/B controlled_ab";
        expected[1].token = cab;
        expected[1].zh = qa_zh_controlled(cab);
        expected[1].klass = qa_controlled_class(cab);
        expected[2].label = "硬件证据 hardware_evidence";
        expected[2].token = hw;
        expected[2].zh = qa_zh_hardware(hw);
        expected[2].klass = qa_hardware_class(hw);
        expected[3].label = "代价 side_effect";
        expected[3].token = side;
        expected[3].zh = qa_zh_side_effect(side);
        expected[3].klass = qa_side_effect_class(side);
        expected_count = 4u;
    }
    while ((p = strstr(p, "<div class=\"result-card\">")) != NULL) {
        const char *end = strstr(p + 26u, "</div>");
        qa_buf block;
        qa_buf label;
        char klass[64];
        size_t index = found;

        if (end == NULL) {
            QA_CHECK(ctx, 0, "unterminated result-card");
            return;
        }
        qa_buf_init(&block);
        qa_buf_init(&label);
        (void)qa_buf_append(&block, p, (size_t)(end + 6u - p));
        qa_check_contains(ctx, block.data, "<span class=\"label\">", "result-card label span");
        if (qa_extract_text(block.data, block.len, "<span class=\"label\">", "</span>", 0u, &label) != 0) {
            QA_CHECK(ctx, 0, "result-card label missing");
        }
        if (index < expected_count) {
            QA_CHECK_EQ_STR(ctx, label.data, expected[index].label, "result-card label");
            QA_CHECK(ctx, qa_extract_pill_class(block.data, klass, sizeof(klass)),
                     "result-card pill missing for %s", expected[index].label);
            if (expected[index].klass != NULL) {
                QA_CHECK_EQ_STR(ctx, klass, expected[index].klass, "result-card pill class");
            }
            if (rep->kind == QA_HTML_KIND_TRACE && index == 2u) {
                QA_CHECK(ctx, strcmp(klass, "st-good") != 0 && strcmp(klass, "st-info") != 0,
                         "unverified hardware_evidence must not use success/info class");
            }
            qa_check_contains(ctx, block.data, expected[index].token, "result-card raw token");
            if (expected[index].zh != NULL) {
                qa_check_contains(ctx, block.data, expected[index].zh, "result-card Chinese label");
            }
            if (rep->kind == QA_HTML_KIND_TRACE && index == 2u) {
                qa_check_contains(ctx, block.data, "未验证", "hardware unverified Chinese marker");
                qa_check_contains(ctx, block.data, "unverified", "hardware unverified token");
            }
        } else {
            QA_CHECK(ctx, 0, "unexpected extra result-card");
        }
        qa_buf_free(&block);
        qa_buf_free(&label);
        ++found;
        p = end + 6u;
    }
    QA_CHECK(ctx, found == expected_count, "result-card count expected %lu got %lu",
             (unsigned long)expected_count, (unsigned long)found);
    (void)qa_count_marker;
}

static void qa_check_benefit_cards(qa_ctx *ctx, const char *html, size_t len, const qa_report *rep)
{
    qa_buf section;
    const qa_metric *expected[QA_REPORT_MAX_METRICS];
    size_t expected_count = 0u;
    size_t i;
    const char *p;
    size_t found = 0u;
    const char *start_pos;
    const char *end_pos;
    qa_buf caption;
    int target_count = qa_report_target_count(rep);
    int side_count = qa_report_side_count(rep);
    int shown = qa_report_shown_side_cards(rep);

    qa_buf_init(&section);
    qa_buf_init(&caption);
    (void)len;
    start_pos = strstr(html, "<h2>主收益与代价摘要</h2>");
    if (start_pos == NULL) {
        QA_CHECK(ctx, 0, "benefit/cost section missing");
        qa_buf_free(&section);
        return;
    }
    end_pos = strstr(start_pos, "</section>");
    if (end_pos == NULL) {
        QA_CHECK(ctx, 0, "benefit/cost section unterminated");
        qa_buf_free(&section);
        return;
    }
    (void)qa_buf_append(&section, start_pos, (size_t)(end_pos - start_pos));

    for (i = 0u; i < rep->metric_count; ++i) {
        const qa_metric *m = &rep->metrics[i];
        if (strcmp(m->role, "target") == 0) {
            expected[expected_count++] = m;
        }
    }
    for (i = 0u; i < rep->metric_count; ++i) {
        const qa_metric *m = &rep->metrics[i];
        if (strcmp(m->role, "side_effect") == 0 && (!m->valid || !qa_metric_delta_is_zero(m))) {
            expected[expected_count++] = m;
        }
    }
    if (target_count == 0) {
        qa_check_contains(ctx, section.data, "报告未提供 role=target 的目标指标。", "no-target caption");
    }
    if (side_count == 0) {
        qa_check_contains(ctx, section.data, "报告未提供 role=side_effect 的副作用指标；代价状态见结论区。",
                          "no-side-effect caption");
    } else if (shown == 0) {
        char cap[128];
        (void)snprintf(cap, sizeof(cap), "副作用指标共 %d 项，报告差量均为 0；完整数值见下方指标表。", side_count);
        qa_check_contains(ctx, section.data, cap, "zero side-effect caption");
    } else if (shown < side_count) {
        char cap[160];
        (void)snprintf(cap, sizeof(cap),
                       "上方列出报告中有非零差量或无效的副作用指标（其余 %d 项差量为 0，完整列表见下方指标表）。",
                       side_count - shown);
        qa_check_contains(ctx, section.data, cap, "partial side-effect caption");
    } else {
        qa_check_contains(ctx, section.data, "上方列出报告中有非零差量或无效的全部副作用指标（完整列表见下方指标表）。",
                          "all side-effect caption");
    }
    qa_check_contains(ctx, section.data,
                      "摘要只引用报告既有字段与数值：不跨单位评分，不补造阈值、百分比或时间序列。",
                      "summary boundaries caption");

    p = section.data;
    while ((p = strstr(p, "<article class=\"metric-card")) != NULL) {
        const char *article_end = strstr(p, "</article>");
        qa_buf block;
        qa_buf id;
        qa_buf label;
        int is_invalid;
        const qa_metric *m;

        if (article_end == NULL) {
            QA_CHECK(ctx, 0, "unterminated metric-card");
            break;
        }
        is_invalid = strstr(p, "metric-card invalid\">") != NULL && strstr(p, "metric-card invalid\">") < article_end;
        qa_buf_init(&block);
        qa_buf_init(&id);
        qa_buf_init(&label);
        (void)qa_buf_append(&block, p, (size_t)(article_end + 10u - p));
        qa_check_contains(ctx, block.data, "<div class=\"metric-head\">", "metric-card head");
        if (qa_extract_text(block.data, block.len, "<code>", "</code>", 0u, &id) != 0) {
            QA_CHECK(ctx, 0, "metric-card id missing");
        }
        if (qa_extract_text(block.data, block.len, "<div class=\"metric-label\">", "</div>", 0u, &label) != 0) {
            QA_CHECK(ctx, 0, "metric-card label missing");
        }
        if (found < expected_count) {
            m = expected[found];
            QA_CHECK_EQ_STR(ctx, id.data, m->id, "metric-card id");
            QA_CHECK_EQ_STR(ctx, label.data, qa_dash(m->label), "metric-card label");
            QA_CHECK(ctx, is_invalid == !m->valid, "metric-card invalid class mismatch for %s", m->id);
            if (m->valid) {
                const char *a_label = rep->kind == QA_HTML_KIND_TRACE ? "A 臂（基线/前）" : "OFF（A 臂）";
                const char *b_label = rep->kind == QA_HTML_KIND_TRACE ? "B 臂（候选/后）" : "ON（B 臂）";
                char a_prefix[96];
                char b_prefix[96];
                char delta_prefix[96];
                char unit_prefix[96];
                (void)snprintf(a_prefix, sizeof(a_prefix), "<span>%s：<b>", a_label);
                (void)snprintf(b_prefix, sizeof(b_prefix), "<span>%s：<b>", b_label);
                (void)snprintf(delta_prefix, sizeof(delta_prefix), "<span>差量 (B−A)：<b>");
                (void)snprintf(unit_prefix, sizeof(unit_prefix), "<span>单位：<b>");
                qa_check_pattern(ctx, block.data, a_prefix, m->a, "</b></span>", "metric-card A value");
                qa_check_pattern(ctx, block.data, b_prefix, m->b, "</b></span>", "metric-card B value");
                qa_check_pattern(ctx, block.data, delta_prefix, m->delta, "</b></span>", "metric-card delta");
                qa_check_pattern(ctx, block.data, unit_prefix, m->unit, "</b></span>", "metric-card unit");
                qa_check_pattern(ctx, block.data, "方向：<b>", qa_zh_direction(m->direction), "</b>", "metric-card direction zh");
                qa_check_pattern(ctx, block.data, "<code>", m->direction, "</code>", "metric-card direction token");
            } else {
                qa_check_pattern(ctx, block.data, "无效：", m->invalid_reason, "</div>", "metric-card invalid reason");
                qa_check_contains(ctx, block.data, "数值：—（报告未提供有效数值，不按 0 处理）",
                                  "metric-card invalid value placeholder");
                qa_check_pattern(ctx, block.data, "<span>单位：", m->unit, "</span>", "metric-card invalid unit");
                qa_check_pattern(ctx, block.data, "方向：", qa_zh_direction(m->direction), " <code>",
                                 "metric-card invalid direction");
            }
        } else {
            QA_CHECK(ctx, 0, "unexpected extra metric-card");
        }
        qa_buf_free(&block);
        qa_buf_free(&id);
        qa_buf_free(&label);
        ++found;
        p = article_end + 10u;
    }
    QA_CHECK(ctx, found == expected_count, "metric-card count expected %lu got %lu",
             (unsigned long)expected_count, (unsigned long)found);
    qa_buf_free(&section);
    qa_buf_free(&caption);
}

static void qa_check_metrics_table(qa_ctx *ctx, const char *html, size_t len, const qa_report *rep)
{
    const char *summary = strstr(html, "<summary>完整指标表（");
    const char *tbody;
    const char *tbody_end;
    qa_row_iter it;
    qa_html_row row;
    size_t index = 0u;
    int rc;

    QA_CHECK(ctx, summary != NULL, "complete metrics table summary missing");
    (void)len;
    if (summary == NULL) {
        return;
    }
    {
        char expected[64];
        (void)snprintf(expected, sizeof(expected), "<summary>完整指标表（%lu 项，可折叠）</summary>",
                       (unsigned long)rep->metric_count);
        qa_check_contains(ctx, html, expected, "metrics table count summary");
    }
    tbody = strstr(summary, "<tbody>");
    if (tbody == NULL) {
        QA_CHECK(ctx, 0, "metrics table tbody missing");
        return;
    }
    tbody += 7u;
    tbody_end = strstr(tbody, "</tbody>");
    if (tbody_end == NULL) {
        QA_CHECK(ctx, 0, "metrics table tbody closing missing");
        return;
    }
    qa_row_iter_init(&it, tbody, tbody_end);
    while ((rc = qa_row_next(&it, &row)) > 0) {
        if (row.cell_count != 11u) {
            QA_CHECK(ctx, 0, "metrics table row %lu has %lu cells", (unsigned long)index,
                     (unsigned long)row.cell_count);
            ++index;
            continue;
        }
        if (index < rep->metric_count) {
            const qa_metric *m = &rep->metrics[index];
            char role_exp[96];
            char dir_exp[96];
            char idx_exp[32];
            (void)snprintf(idx_exp, sizeof(idx_exp), "%lu", (unsigned long)(index + 1u));
            (void)snprintf(role_exp, sizeof(role_exp), "%s %s", qa_zh_role(m->role), m->role);
            (void)snprintf(dir_exp, sizeof(dir_exp), "%s %s", qa_zh_direction(m->direction), m->direction);
            QA_CHECK_EQ_STR(ctx, row.cells[0], idx_exp, "metric table #");
            QA_CHECK_EQ_STR(ctx, row.cells[1], m->id, "metric table id");
            QA_CHECK_EQ_STR(ctx, row.cells[2], qa_dash(m->label), "metric table label");
            QA_CHECK_EQ_STR(ctx, row.cells[3], role_exp, "metric table role");
            QA_CHECK_EQ_STR(ctx, row.cells[4], dir_exp, "metric table direction");
            QA_CHECK_EQ_STR(ctx, row.cells[5], qa_dash(m->unit), "metric table unit");
            QA_CHECK_EQ_STR(ctx, row.cells[6], m->valid ? qa_dash(m->a) : "—", "metric table A value");
            QA_CHECK_EQ_STR(ctx, row.cells[7], m->valid ? qa_dash(m->b) : "—", "metric table B value");
            QA_CHECK_EQ_STR(ctx, row.cells[8], m->valid ? qa_dash(m->delta) : "—", "metric table delta");
            QA_CHECK_EQ_STR(ctx, row.cells[9], m->valid ? "有效（true）" : "无效（false）", "metric table valid");
            QA_CHECK_EQ_STR(ctx, row.cells[10], m->valid ? "—" : qa_dash(m->invalid_reason),
                            "metric table invalid reason");
            if (!m->valid) {
                QA_CHECK(ctx, strcmp(row.cells[6], "0") != 0 && strcmp(row.cells[7], "0") != 0 &&
                         strcmp(row.cells[8], "0") != 0, "invalid metric %s shows 0 instead of dash", m->id);
            }
        } else {
            QA_CHECK(ctx, 0, "unexpected extra metric table row at index %lu", (unsigned long)index);
        }
        ++index;
    }
    if (rc < 0) {
        QA_CHECK(ctx, 0, "metrics table row parse failure");
    }
    QA_CHECK(ctx, index == rep->metric_count, "metrics table row count expected %lu got %lu",
             (unsigned long)rep->metric_count, (unsigned long)index);
}

static void qa_check_raw_fields(qa_ctx *ctx, const char *html, const qa_report *rep)
{
    const char *details = strstr(html, "<details class=\"fold\" open><summary>报告原始字段</summary>");
    const char *tbody;
    const char *tbody_end;
    static const char *const image_keys[] = {
        "case_id", "module", "scene", "provenance", "data_note", "source_id", "source_frames",
        "exposure_group", "arm_a_config", "arm_b_config", "switch_confirmed", "evaluator_version",
        "contract_version", "verdict", "verdict_reason", "side_effect", "side_effect_note",
        "crop_frame_offset"
    };
    static const char *const trace_keys[] = {
        "trace_schema", "module", "trace_id", "source", "device", "scene", "provenance", "data_note",
        "time_basis", "sync_tolerance_ms", "frame_count", "event_count", "reference_count",
        "log_format", "log_format_reason", "controlled_ab", "controlled_ab_reason", "hardware_evidence",
        "hardware_evidence_reason", "side_effect", "side_effect_note", "missing_fields",
        "frame_reference_missing"
    };
    const char *const *keys = rep->kind == QA_HTML_KIND_TRACE ? trace_keys : image_keys;
    size_t key_count = rep->kind == QA_HTML_KIND_TRACE ? sizeof(trace_keys) / sizeof(trace_keys[0])
                                                       : sizeof(image_keys) / sizeof(image_keys[0]);
    qa_row_iter it;
    qa_html_row row;
    size_t index = 0u;
    int rc;

    QA_CHECK(ctx, details != NULL, "raw fields details missing");
    if (details == NULL) {
        return;
    }
    tbody = strstr(details, "<tbody>");
    if (tbody == NULL) {
        QA_CHECK(ctx, 0, "raw fields tbody missing");
        return;
    }
    tbody += 7u;
    tbody_end = strstr(tbody, "</tbody>");
    if (tbody_end == NULL) {
        QA_CHECK(ctx, 0, "raw fields tbody closing missing");
        return;
    }
    qa_row_iter_init(&it, tbody, tbody_end);
    while ((rc = qa_row_next(&it, &row)) > 0) {
        if (row.cell_count != 2u) {
            QA_CHECK(ctx, 0, "raw fields row %lu has %lu cells", (unsigned long)index,
                     (unsigned long)row.cell_count);
            ++index;
            continue;
        }
        if (index < key_count) {
            const char *value = qa_report_key(rep, keys[index]);
            QA_CHECK_EQ_STR(ctx, row.cells[0], keys[index], "raw field key");
            QA_CHECK(ctx, value != NULL, "report model missing key %s", keys[index]);
            QA_CHECK_EQ_STR(ctx, row.cells[1], qa_dash(value), "raw field value");
        } else {
            QA_CHECK(ctx, 0, "unexpected extra raw field row");
        }
        ++index;
    }
    if (rc < 0) {
        QA_CHECK(ctx, 0, "raw fields row parse failure");
    }
    QA_CHECK(ctx, index == key_count, "raw field count expected %lu got %lu", (unsigned long)key_count,
             (unsigned long)index);
    QA_CHECK(ctx, rep->key_count == key_count, "summary key count expected %lu got %lu",
             (unsigned long)key_count, (unsigned long)rep->key_count);
}

static void qa_check_references(qa_ctx *ctx, const char *html, const qa_report *rep)
{
    const char *summary = strstr(html, "<summary>参考声明 references（");
    const char *head_end;
    const char *tbody;
    const char *tbody_end;
    char count_text[64];
    qa_row_iter it;
    qa_html_row row;
    size_t index = 0u;
    int rc;

    if (rep->kind != QA_HTML_KIND_TRACE) {
        QA_CHECK(ctx, summary == NULL, "image report must not contain references block");
        return;
    }
    QA_CHECK(ctx, summary != NULL, "trace references block missing");
    if (summary == NULL) {
        return;
    }
    (void)snprintf(count_text, sizeof(count_text), "<summary>参考声明 references（%lu 项）</summary>",
                   (unsigned long)rep->reference_count);
    qa_check_contains(ctx, html, count_text, "references count summary");
    head_end = strstr(summary, "</summary>");
    if (head_end == NULL) {
        QA_CHECK(ctx, 0, "references summary unterminated");
        return;
    }
    if (rep->reference_count == 0u) {
        qa_check_contains(ctx, html, "报告未包含参考声明。", "no references text");
        return;
    }
    tbody = strstr(head_end, "<tbody>");
    if (tbody == NULL) {
        QA_CHECK(ctx, 0, "references tbody missing");
        return;
    }
    tbody += 7u;
    tbody_end = strstr(tbody, "</tbody>");
    if (tbody_end == NULL) {
        QA_CHECK(ctx, 0, "references tbody closing missing");
        return;
    }
    qa_row_iter_init(&it, tbody, tbody_end);
    while ((rc = qa_row_next(&it, &row)) > 0) {
        if (row.cell_count != 10u) {
            QA_CHECK(ctx, 0, "reference row %lu has %lu cells", (unsigned long)index,
                     (unsigned long)row.cell_count);
            ++index;
            continue;
        }
        if (index < rep->reference_count) {
            const qa_reference *r = &rep->references[index];
            QA_CHECK_EQ_STR(ctx, row.cells[0], qa_dash(r->name), "reference name");
            QA_CHECK_EQ_STR(ctx, row.cells[1], qa_dash(r->kind), "reference kind");
            QA_CHECK_EQ_STR(ctx, row.cells[2], qa_dash(r->present), "reference present");
            QA_CHECK_EQ_STR(ctx, row.cells[3], qa_dash(r->valid), "reference valid");
            QA_CHECK_EQ_STR(ctx, row.cells[4], qa_dash(r->independent), "reference independent");
            QA_CHECK_EQ_STR(ctx, row.cells[5], r->has_value ? qa_dash(r->value) : "n/a", "reference value");
            QA_CHECK_EQ_STR(ctx, row.cells[6], qa_dash(r->unit), "reference unit");
            QA_CHECK_EQ_STR(ctx, row.cells[7], r->has_time_ms ? qa_dash(r->time_ms) : "n/a", "reference time_ms");
            QA_CHECK_EQ_STR(ctx, row.cells[8], qa_dash(r->source), "reference source");
            QA_CHECK_EQ_STR(ctx, row.cells[9], qa_dash(r->missing_reason), "reference missing_reason");
        } else {
            QA_CHECK(ctx, 0, "unexpected extra reference row");
        }
        ++index;
    }
    if (rc < 0) {
        QA_CHECK(ctx, 0, "references row parse failure");
    }
    QA_CHECK(ctx, index == rep->reference_count, "reference row count expected %lu got %lu",
             (unsigned long)rep->reference_count, (unsigned long)index);
}

static void qa_check_missing_evidence(qa_ctx *ctx, const char *html, size_t len, const qa_report *rep)
{
    const char *start = strstr(html, "<h2>缺失证据与边界</h2>");
    const char *end;
    qa_buf section;
    int any = 0;

    qa_buf_init(&section);
    (void)len;
    QA_CHECK(ctx, start != NULL, "missing evidence section missing");
    if (start == NULL) {
        qa_buf_free(&section);
        return;
    }
    end = strstr(start, "</section>");
    if (end == NULL) {
        QA_CHECK(ctx, 0, "missing evidence section unterminated");
        qa_buf_free(&section);
        return;
    }
    (void)qa_buf_append(&section, start, (size_t)(end - start));
    if (rep->kind == QA_HTML_KIND_IMAGE) {
        const char *verdict = qa_header_key(rep, "verdict");
        const char *switch_confirmed = qa_header_key(rep, "switch_confirmed");
        const char *side = qa_header_key(rep, "side_effect");
        size_t i;
        int missing_slots = 0;

        if (strcmp(verdict, "unverified") == 0) {
            qa_check_pattern(ctx, section.data, "<li>结论未验证（unverified）：", qa_header_key(rep, "verdict_reason"),
                             "</li>", "missing-evidence unverified verdict");
            any = 1;
        }
        if (strcmp(switch_confirmed, "yes") != 0) {
            qa_check_pattern(ctx, section.data, "<li>开关确认状态非 yes：<code>", switch_confirmed, "</code></li>",
                             "missing-evidence switch not confirmed");
            any = 1;
        }
        if (strcmp(side, "unmeasured") == 0) {
            qa_check_pattern(ctx, section.data, "<li>副作用未测量（unmeasured）：",
                             qa_header_key(rep, "side_effect_note"), "</li>",
                             "missing-evidence unmeasured side effect");
            any = 1;
        }
        for (i = 0u; i < rep->metric_count; ++i) {
            const qa_metric *m = &rep->metrics[i];
            if (!m->valid) {
                qa_check_pattern(ctx, section.data, "<li>指标 <code>", m->id, "</code> 无效：",
                                 "missing-evidence invalid metric prefix");
                qa_check_escaped_contains(ctx, section.data, m->invalid_reason,
                                          "missing-evidence invalid metric reason");
                any = 1;
            }
        }
        for (i = 0u; i < rep->crop_error_count; ++i) {
            const char *raw = rep->crop_errors[i];
            const char *colon = strstr(raw, ": ");
            if (colon != NULL) {
                char left[300];
                size_t llen = (size_t)(colon - raw);
                if (llen >= sizeof(left)) { llen = sizeof(left) - 1u; }
                memcpy(left, raw, llen);
                left[llen] = '\0';
                qa_check_escaped_contains(ctx, section.data, left, "missing-evidence crop_error left");
                qa_check_escaped_contains(ctx, section.data, colon + 2, "missing-evidence crop_error reason");
            } else {
                qa_check_escaped_contains(ctx, section.data, raw, "missing-evidence crop_error");
            }
            any = 1;
        }
        for (i = 0u; i < rep->crop_count; ++i) {
            const qa_crop *crop = &rep->crops[i];
            size_t k;
            for (k = 0u; k < 4u; ++k) {
                if (!crop->available[k]) {
                    ++missing_slots;
                }
            }
        }
        if (missing_slots > 0) {
            QA_CHECK(ctx, qa_count_substr(section.data, " 图像不可用：") == (size_t)missing_slots,
                     "missing image evidence count expected %d", missing_slots);
            any = 1;
        }
        if (!any && rep->crop_count == 0u && rep->crop_error_count == 0u) {
            qa_check_contains(ctx, section.data, "报告未提供局部图记录（无 crop 行）。",
                              "no-crop missing evidence");
        }
    } else {
        const char *lf = qa_header_key(rep, "log_format");
        const char *cab = qa_header_key(rep, "controlled_ab");
        const char *hw = qa_header_key(rep, "hardware_evidence");
        const char *side = qa_header_key(rep, "side_effect");
        const char *missing_fields = qa_header_key(rep, "missing_fields");
        const char *frame_missing = qa_header_key(rep, "frame_reference_missing");
        size_t i;

        if (strcmp(lf, "valid") != 0) {
            qa_check_contains(ctx, section.data, "日志格式状态为", "missing-evidence log_format item");
            qa_check_escaped_contains(ctx, section.data, qa_header_key(rep, "log_format_reason"),
                                      "missing-evidence log_format reason");
            any = 1;
        }
        if (strcmp(cab, "unverified") == 0) {
            qa_check_pattern(ctx, section.data, "<li>受控 A/B 未验证（unverified）：",
                             qa_header_key(rep, "controlled_ab_reason"), "</li>",
                             "missing-evidence controlled_ab unverified");
            any = 1;
        }
        if (strcmp(hw, "confirmed") != 0) {
            if (strcmp(hw, "unverified") == 0) {
                qa_check_pattern(ctx, section.data, "<li>硬件证据未验证（unverified）：",
                                 qa_header_key(rep, "hardware_evidence_reason"), "</li>",
                                 "missing-evidence hardware unverified");
            } else {
                qa_check_contains(ctx, section.data, qa_header_key(rep, "hardware_evidence_reason"),
                                  "missing-evidence hardware reason");
            }
            QA_CHECK(ctx, qa_count_substr(section.data, "硬件证据") >= 1u,
                     "missing-evidence hardware marker");
            any = 1;
        }
        if (strcmp(side, "unmeasured") == 0) {
            qa_check_pattern(ctx, section.data, "<li>副作用/代价未测量（unmeasured）：",
                             qa_header_key(rep, "side_effect_note"), "</li>",
                             "missing-evidence trace unmeasured side effect");
            any = 1;
        }
        if (missing_fields[0] != '\0' && strcmp(missing_fields, "-") != 0) {
            qa_check_pattern(ctx, section.data, "<li>缺失字段 missing_fields：", missing_fields, "</li>",
                             "missing-evidence missing_fields");
            any = 1;
        }
        if (frame_missing[0] != '\0' && strcmp(frame_missing, "-") != 0) {
            qa_check_pattern(ctx, section.data, "<li>帧级参考缺失 frame_reference_missing：", frame_missing,
                             "</li>", "missing-evidence frame_reference_missing");
            any = 1;
        }
        for (i = 0u; i < rep->reference_count; ++i) {
            const qa_reference *r = &rep->references[i];
            int needs_review = strcmp(r->present, "yes") != 0 || strcmp(r->valid, "yes") != 0 ||
                               strcmp(r->independent, "yes") != 0 ||
                               (r->missing_reason[0] != '\0' && strcmp(r->missing_reason, "-") != 0);
            if (needs_review) {
                qa_check_pattern(ctx, section.data, "<li>参考 <code>", r->name, "</code>：present=<code>",
                                 "missing-evidence reference name");
                qa_check_contains(ctx, section.data, r->present, "missing-evidence reference present");
                qa_check_contains(ctx, section.data, r->valid, "missing-evidence reference valid");
                any = 1;
            }
        }
        for (i = 0u; i < rep->metric_count; ++i) {
            const qa_metric *m = &rep->metrics[i];
            if (!m->valid) {
                qa_check_pattern(ctx, section.data, "<li>指标 <code>", m->id, "</code> 无效：",
                                 "missing-evidence trace invalid metric");
                qa_check_escaped_contains(ctx, section.data, m->invalid_reason,
                                          "missing-evidence trace invalid reason");
                any = 1;
            }
        }
        if (!any) {
            qa_check_contains(ctx, section.data, "报告未列出缺失字段、无效指标或缺失参考。",
                              "trace clean missing evidence default");
        }
        qa_check_contains(ctx, section.data,
                          "日志 trace 报告不包含 crops/ 局部图；本页不生成任何图像或伪造视觉证据。",
                          "trace no-crops caption");
        qa_check_contains(ctx, section.data,
                          "硬件证据仅为本地日志字段/事件/参考一致性分类，不代表真实设备、传感器、寄存器/标定或真机验收。",
                          "trace hardware boundary caption");
    }
    qa_buf_free(&section);
}

static int qa_extract_attr_from_tag(const char *tag_start, const char *tag_end, const char *want, qa_buf *out)
{
    const char *p = tag_start + 1u;
    while (p < tag_end) {
        size_t ns;
        char name[40];
        size_t nlen;
        while (p < tag_end && (qa_is_ws(*p) || *p == '/')) {
            ++p;
        }
        if (p >= tag_end) {
            return -1;
        }
        ns = (size_t)(p - tag_start);
        while (p < tag_end && !qa_is_ws(*p) && *p != '=' && *p != '>') {
            ++p;
        }
        nlen = (size_t)(p - tag_start) - ns;
        qa_copy_lower(tag_start + ns, nlen, name, sizeof(name));
        while (p < tag_end && qa_is_ws(*p)) {
            ++p;
        }
        if (p < tag_end && *p == '=') {
            ++p;
            while (p < tag_end && qa_is_ws(*p)) {
                ++p;
            }
            if (p < tag_end && (*p == '"' || *p == '\'')) {
                char q = *p++;
                const char *vs = p;
                while (p < tag_end && *p != q) {
                    ++p;
                }
                if (p >= tag_end) {
                    return -1;
                }
                if (strcmp(name, want) == 0) {
                    return qa_buf_append(out, vs, (size_t)(p - vs));
                }
                ++p;
            } else {
                const char *vs = p;
                while (p < tag_end && !qa_is_ws(*p) && *p != '>') {
                    ++p;
                }
                if (strcmp(name, want) == 0) {
                    return qa_buf_append(out, vs, (size_t)(p - vs));
                }
            }
        } else if (strcmp(name, want) == 0) {
            return qa_buf_append(out, "", 0u);
        }
    }
    return -1;
}

static void qa_check_crops(qa_ctx *ctx, const char *html, size_t len, const qa_report *rep, size_t *img_count_out)
{
    const char *start = strstr(html, "<h2>局部图像对照（同一 ROI）</h2>");
    const char *end;
    qa_buf section;
    const char *p;
    size_t roi_index = 0u;
    static const char *const titles[4] = {
        "OFF（A 臂）", "ON（B 臂）", "OFF｜ON 并排图", "绝对差异图 |OFF−ON|"
    };
    static const char *const caption_needles[4] = {
        "同一显示换算", "同一显示换算", "4 像素灰条", "0–255"
    };

    qa_buf_init(&section);
    if (rep->kind != QA_HTML_KIND_IMAGE) {
        QA_CHECK(ctx, start == NULL, "trace report must not contain crops section");
        QA_CHECK(ctx, strstr(html, "<div class=\"crop-roi\">") == NULL, "trace report has crop ROI block");
        QA_CHECK(ctx, strstr(html, "查看原尺寸") == NULL, "trace report has crop zoom control");
        QA_CHECK(ctx, strstr(html, "<img") == NULL, "trace report contains an img element");
        QA_CHECK(ctx, img_count_out == NULL || *img_count_out == 0u, "trace report has embedded images");
        qa_buf_free(&section);
        return;
    }
    QA_CHECK(ctx, start != NULL, "crops section missing for image report");
    if (start == NULL) {
        qa_buf_free(&section);
        return;
    }
    end = strstr(start, "</section>");
    if (end == NULL) {
        QA_CHECK(ctx, 0, "crops section unterminated");
        qa_buf_free(&section);
        return;
    }
    (void)qa_buf_append(&section, start, (size_t)(end - start));
    qa_check_contains(ctx, section.data,
                      "每个 ROI 展示报告 crops/ 引用的 OFF（A 臂）、ON（B 臂）、并排图与逐通道绝对差异图",
                      "crops intro");
    qa_check_contains(ctx, section.data, "并排图宽度 = 2×ROI 宽度 + 4 像素灰条", "crops AB geometry caption");
    qa_check_contains(ctx, section.data, "差异图取值 0–255，不放大、不缩放，0 表示两臂相同", "crops diff caption");
    qa_check_contains(ctx, section.data, "仅 CSS，无 JavaScript", "crops no-JS caption");
    if (rep->crop_count == 0u && rep->crop_error_count == 0u) {
        qa_check_contains(ctx, section.data, "报告未提供任何局部图记录（无 crop 行）；本页不生成占位图或虚构图像。",
                          "no crop records note");
    }
    p = section.data;
    while ((p = strstr(p, "<div class=\"crop-roi\">")) != NULL) {
        const char *next = strstr(p + 22u, "<div class=\"crop-roi\">");
        const char *block_end = next != NULL ? next : section.data + section.len;
        qa_buf block;
        qa_buf roi_text;
        const char *fig;
        int k = 0;
        const qa_crop *crop;

        qa_buf_init(&block);
        qa_buf_init(&roi_text);
        (void)qa_buf_append(&block, p, (size_t)(block_end - p));
        if (qa_extract_text(block.data, block.len, "<h3>ROI：<code>", "</code></h3>", 0u, &roi_text) != 0) {
            QA_CHECK(ctx, 0, "crop ROI title missing");
        }
        if (roi_index < rep->crop_count) {
            crop = &rep->crops[roi_index];
            QA_CHECK_EQ_STR(ctx, roi_text.data, crop->roi, "crop ROI name/order");
            QA_CHECK(ctx, qa_count_substr(block.data, "<figure class=\"crop-figure\">") == 4u,
                     "crop ROI %s figure count must be 4", crop->roi);
            fig = block.data;
            while ((fig = strstr(fig, "<figure class=\"crop-figure\">")) != NULL && k < 4) {
                const char *fig_end = strstr(fig, "</figure>");
                qa_buf figure;
                qa_buf caption;
                if (fig_end == NULL) {
                    QA_CHECK(ctx, 0, "unterminated crop figure");
                    break;
                }
                qa_buf_init(&figure);
                qa_buf_init(&caption);
                (void)qa_buf_append(&figure, fig, (size_t)(fig_end + 9u - fig));
                if (qa_extract_text(figure.data, figure.len, "<figcaption>", "</figcaption>", 0u, &caption) != 0) {
                    QA_CHECK(ctx, 0, "crop figcaption missing");
                }
                if (crop->available[k]) {
                    char expected_caption[256];
                    const char *img_start;
                    const char *img_gt;
                    qa_buf src;
                    qa_buf width_attr;
                    qa_buf height_attr;
                    qa_buf alt_attr;
                    qa_image_info info;
                    unsigned int wa = 0u;
                    unsigned int ha = 0u;
                    (void)snprintf(expected_caption, sizeof(expected_caption), "%s %u×%u 像素", titles[k],
                                   crop->width[k], crop->height[k]);
                    QA_CHECK_EQ_STR(ctx, caption.data, expected_caption, "crop figcaption text/dimensions");
                    qa_check_contains(ctx, figure.data, ">查看原尺寸</label>", "crop zoom label");
                    qa_check_contains(ctx, figure.data, "class=\"orig-toggle\" type=\"checkbox\"", "crop zoom checkbox");
                    img_start = strstr(figure.data, "<img ");
                    QA_CHECK(ctx, img_start != NULL, "crop %s/%d missing img", crop->roi, k);
                    if (img_start != NULL) {
                        img_gt = strchr(img_start, '>');
                        QA_CHECK(ctx, img_gt != NULL, "crop img unterminated");
                        if (img_gt != NULL) {
                            qa_buf_init(&src);
                            qa_buf_init(&width_attr);
                            qa_buf_init(&height_attr);
                            qa_buf_init(&alt_attr);
                            QA_CHECK(ctx, qa_extract_attr_from_tag(img_start, img_gt, "src", &src) == 0 &&
                                     src.data != NULL, "crop img src missing");
                            QA_CHECK(ctx, qa_extract_attr_from_tag(img_start, img_gt, "width", &width_attr) == 0,
                                     "crop img width missing");
                            QA_CHECK(ctx, qa_extract_attr_from_tag(img_start, img_gt, "height", &height_attr) == 0,
                                     "crop img height missing");
                            QA_CHECK(ctx, qa_extract_attr_from_tag(img_start, img_gt, "alt", &alt_attr) == 0,
                                     "crop img alt missing");
                            if (src.data != NULL) {
                                QA_CHECK(ctx, qa_validate_data_uri(src.data, src.len, &info) == 1,
                                         "crop data URI invalid for %s/%d", crop->roi, k);
                                if (info.ok) {
                                    QA_CHECK(ctx, info.width == crop->width[k] && info.height == crop->height[k],
                                             "crop decoded dims %ux%u expected %ux%u for %s/%d", info.width,
                                             info.height, crop->width[k], crop->height[k], crop->roi, k);
                                }
                            }
                            if (width_attr.data != NULL) {
                                wa = (unsigned int)strtoul(width_attr.data, NULL, 10);
                            }
                            if (height_attr.data != NULL) {
                                ha = (unsigned int)strtoul(height_attr.data, NULL, 10);
                            }
                            QA_CHECK(ctx, wa == crop->width[k] && ha == crop->height[k],
                                     "crop img attrs %ux%u expected %ux%u for %s/%d", wa, ha, crop->width[k],
                                     crop->height[k], crop->roi, k);
                            if (alt_attr.data != NULL) {
                                char expected_alt[256];
                                (void)snprintf(expected_alt, sizeof(expected_alt), "ROI %s %s", crop->roi, titles[k]);
                                QA_CHECK_EQ_STR(ctx, alt_attr.data, expected_alt, "crop img alt");
                            }
                            qa_buf_free(&src);
                            qa_buf_free(&width_attr);
                            qa_buf_free(&height_attr);
                            qa_buf_free(&alt_attr);
                        }
                    }
                    QA_CHECK(ctx, strstr(figure.data, "该图不可用") == NULL, "present crop shows missing placeholder");
                } else {
                    const char *miss = strstr(figure.data, "<div class=\"img-missing\">该图不可用：");
                    QA_CHECK(ctx, miss != NULL, "unavailable crop %s/%d lacks honest placeholder", crop->roi, k);
                    QA_CHECK(ctx, strstr(figure.data, "<img ") == NULL, "unavailable crop %s/%d fabricated img",
                             crop->roi, k);
                    QA_CHECK_EQ_STR(ctx, caption.data, titles[k], "unavailable crop caption");
                    if (miss != NULL) {
                        const char *close = strstr(miss, "</div>");
                        QA_CHECK(ctx, close != NULL && close > miss + 20, "unavailable crop reason missing");
                    }
                }
                qa_check_contains(ctx, figure.data, caption_needles[k], "crop kind caption");
                qa_buf_free(&figure);
                qa_buf_free(&caption);
                fig = fig_end + 9u;
                ++k;
            }
            QA_CHECK(ctx, k == 4, "crop ROI %s has %d figures, expected 4", crop->roi, k);
        } else {
            QA_CHECK(ctx, 0, "unexpected extra crop ROI block");
        }
        qa_buf_free(&block);
        qa_buf_free(&roi_text);
        ++roi_index;
        p = block_end;
    }
    QA_CHECK(ctx, roi_index == rep->crop_count, "crop ROI block count expected %lu got %lu",
             (unsigned long)rep->crop_count, (unsigned long)roi_index);

    if (rep->crop_error_count > 0u) {
        const char *err_head = strstr(section.data, "<h3>局部图错误（crop_error）</h3>");
        QA_CHECK(ctx, err_head != NULL, "crop_error block heading missing");
        if (err_head != NULL) {
            const char *err_end = strstr(err_head, "</ul>");
            qa_buf err_block;
            size_t i;
            qa_buf_init(&err_block);
            if (err_end != NULL) {
                (void)qa_buf_append(&err_block, err_head, (size_t)(err_end - err_head));
                for (i = 0u; i < rep->crop_error_count; ++i) {
                    const char *raw = rep->crop_errors[i];
                    const char *colon = strstr(raw, ": ");
                    if (colon != NULL) {
                        char left[300];
                        size_t llen = (size_t)(colon - raw);
                        if (llen >= sizeof(left)) { llen = sizeof(left) - 1u; }
                        memcpy(left, raw, llen);
                        left[llen] = '\0';
                        qa_check_escaped_contains(ctx, err_block.data, left, "crop_error ROI/token");
                        qa_check_escaped_contains(ctx, err_block.data, colon + 2, "crop_error reason");
                    } else {
                        qa_check_escaped_contains(ctx, err_block.data, raw, "crop_error text");
                    }
                }
            } else {
                QA_CHECK(ctx, 0, "crop_error list unterminated");
            }
            qa_buf_free(&err_block);
        }
    }
    qa_buf_free(&section);
    (void)len;
    (void)img_count_out;
}

static void qa_check_frozen(qa_ctx *ctx, const qa_report *rep, const qa_html_case_expect *frozen)
{
    const qa_metric *target;
    size_t i;

    if (frozen == NULL) {
        return;
    }
    QA_CHECK(ctx, (int)rep->kind == (int)frozen->kind, "frozen kind mismatch for %s", frozen->case_id);
    QA_CHECK_EQ_STR(ctx, qa_header_key(rep, rep->kind == QA_HTML_KIND_TRACE ? "trace_id" : "case_id"),
                    frozen->case_id, "frozen case_id");
    QA_CHECK_EQ_STR(ctx, qa_header_key(rep, "module"), frozen->module, "frozen module");
    QA_CHECK_EQ_STR(ctx, qa_header_key(rep, "provenance"), "synthetic_selfcheck", "frozen provenance");
    QA_CHECK_EQ_STR(ctx, qa_report_outcome(rep), frozen->outcome, "frozen outcome");
    QA_CHECK_EQ_STR(ctx, qa_header_key(rep, "side_effect"), frozen->side_effect, "frozen side_effect");
    if (rep->kind == QA_HTML_KIND_TRACE) {
        QA_CHECK_EQ_STR(ctx, qa_header_key(rep, "log_format"), frozen->log_format, "frozen log_format");
        QA_CHECK_EQ_STR(ctx, qa_header_key(rep, "hardware_evidence"), frozen->hardware_evidence,
                        "frozen hardware_evidence");
        QA_CHECK_EQ_STR(ctx, qa_header_key(rep, "hardware_evidence"), "unverified",
                        "synthetic trace hardware_evidence must be unverified");
    } else {
        QA_CHECK_EQ_STR(ctx, qa_header_key(rep, "log_format"), "", "image frozen log_format empty");
    }
    QA_CHECK(ctx, rep->metric_count == frozen->metric_count, "frozen metric_count %s expected %u got %lu",
             frozen->case_id, frozen->metric_count, (unsigned long)rep->metric_count);
    QA_CHECK(ctx, qa_report_invalid_count(rep) == (int)frozen->invalid_metric_count,
             "frozen invalid_metric_count %s expected %u", frozen->case_id, frozen->invalid_metric_count);
    QA_CHECK(ctx, qa_report_target_count(rep) == (int)frozen->target_metric_count,
             "frozen target_metric_count %s expected %u", frozen->case_id, frozen->target_metric_count);
    QA_CHECK(ctx, qa_report_side_count(rep) == (int)frozen->side_metric_count,
             "frozen side_metric_count %s expected %u", frozen->case_id, frozen->side_metric_count);
    QA_CHECK(ctx, qa_report_shown_side_cards(rep) == (int)frozen->shown_side_cards,
             "frozen shown_side_cards %s expected %u", frozen->case_id, frozen->shown_side_cards);
    QA_CHECK(ctx, rep->crop_count == frozen->roi_count, "frozen roi_count %s expected %u got %lu",
             frozen->case_id, frozen->roi_count, (unsigned long)rep->crop_count);
    QA_CHECK(ctx, rep->reference_count == frozen->reference_count, "frozen reference_count %s expected %u got %lu",
             frozen->case_id, frozen->reference_count, (unsigned long)rep->reference_count);
    target = qa_report_first_target(rep);
    QA_CHECK(ctx, target != NULL, "report %s has no target metric", frozen->case_id);
    if (target != NULL) {
        QA_CHECK_EQ_STR(ctx, target->id, frozen->first_target_id, "frozen first target id");
        QA_CHECK_EQ_STR(ctx, target->unit, frozen->first_target_unit, "frozen first target unit");
        QA_CHECK_EQ_STR(ctx, target->direction, frozen->first_target_direction, "frozen first target direction");
        QA_CHECK(ctx, target->valid == frozen->first_target_valid, "frozen first target valid mismatch for %s",
                 frozen->case_id);
        if (target->valid) {
            QA_CHECK_EQ_STR(ctx, target->a, frozen->first_target_a, "frozen first target A");
            QA_CHECK_EQ_STR(ctx, target->b, frozen->first_target_b, "frozen first target B");
            QA_CHECK_EQ_STR(ctx, target->delta, frozen->first_target_delta, "frozen first target delta");
        }
    }
    for (i = 0u; i < rep->crop_count; ++i) {
        size_t k;
        for (k = 0u; k < 4u; ++k) {
            QA_CHECK(ctx, rep->crops[i].available[k] == 1, "baseline report %s crop %s/%lu missing",
                     frozen->case_id, rep->crops[i].roi, (unsigned long)k);
        }
    }
}

static void qa_check_header(qa_ctx *ctx, const char *html, size_t len, const qa_report *rep)
{
    const char *header_start = strstr(html, "<header class=\"hero\">");
    const char *header_end;
    qa_buf header;
    qa_buf text;
    char title_exp[256];
    const char *case_id = qa_header_key(rep, rep->kind == QA_HTML_KIND_TRACE ? "trace_id" : "case_id");
    const char *module = qa_header_key(rep, "module");
    const char *scene = qa_header_key(rep, "scene");

    qa_buf_init(&header);
    qa_buf_init(&text);
    QA_CHECK(ctx, header_start != NULL, "hero header missing");
    if (header_start == NULL) {
        qa_buf_free(&header);
        qa_buf_free(&text);
        return;
    }
    header_end = strstr(header_start, "</header>");
    if (header_end == NULL) {
        QA_CHECK(ctx, 0, "hero header unterminated");
        qa_buf_free(&header);
        qa_buf_free(&text);
        return;
    }
    (void)qa_buf_append(&header, header_start, (size_t)(header_end + 9u - header_start));
    if (qa_extract_text(header.data, header.len, "<h1>", "</h1>", 0u, &text) == 0) {
        QA_CHECK_EQ_STR(ctx, text.data, qa_dash(case_id), "hero h1 case_id");
    } else {
        QA_CHECK(ctx, 0, "hero h1 missing");
    }
    qa_buf_printf(&text, "");
    if (qa_extract_text(header.data, header.len, "<p class=\"meta\">", "</p>", 0u, &text) == 0) {
        char meta_exp[512];
        (void)snprintf(meta_exp, sizeof(meta_exp), "模块 %s · 场景 %s", qa_dash(module), qa_dash(scene));
        QA_CHECK_EQ_STR(ctx, text.data, meta_exp, "hero module/scene");
    } else {
        QA_CHECK(ctx, 0, "hero meta line missing");
    }
    (void)snprintf(title_exp, sizeof(title_exp), "<title>isp-eval 视觉报告 — %s / %s</title>", qa_dash(case_id),
                   qa_dash(module));
    qa_check_contains(ctx, html, title_exp, "document title case_id/module");
    qa_check_contains(ctx, header.data, rep->kind == QA_HTML_KIND_TRACE ? "日志 trace" : "图像 run",
                      "hero report kind eyebrow");
    qa_check_contains(ctx, header.data, "合成自检 synthetic_selfcheck", "provenance badge");
    qa_check_contains(ctx, header.data, "合成自检 · 非真机/非硬件验收", "synthetic badge");
    qa_check_contains(ctx, header.data, "合成自检（synthetic_selfcheck）", "synthetic banner");
    qa_check_contains(ctx, header.data, "不代表真机 ISP 效果", "synthetic banner boundary");
    qa_check_contains(ctx, header.data, "硬件证据不可据此视为已核实。", "synthetic hardware boundary");
    qa_check_result_cards(ctx, header.data, rep);
    qa_check_explanation(ctx, html, len, rep);
    qa_buf_free(&header);
    qa_buf_free(&text);
}

static void qa_check_conclusion(qa_ctx *ctx, const char *html, const qa_report *rep)
{
    const char *marker = rep->kind == QA_HTML_KIND_TRACE ? "<h2>三轴结论与代价（分列）</h2>"
                                                         : "<h2>结论与报告说明</h2>";
    const char *start = strstr(html, marker);
    const char *end;
    qa_buf section;

    qa_buf_init(&section);
    QA_CHECK(ctx, start != NULL, "conclusion section missing");
    if (start == NULL) {
        qa_buf_free(&section);
        return;
    }
    end = strstr(start, "</section>");
    if (end == NULL) {
        QA_CHECK(ctx, 0, "conclusion section unterminated");
        qa_buf_free(&section);
        return;
    }
    (void)qa_buf_append(&section, start, (size_t)(end - start));
    if (rep->kind == QA_HTML_KIND_IMAGE) {
        qa_check_contains(ctx, section.data, "<p><b>结论 verdict：</b>", "conclusion verdict label");
        qa_check_contains(ctx, section.data, qa_header_key(rep, "verdict"), "conclusion verdict token");
        qa_check_pattern(ctx, section.data, "<b>原因：</b><code>", qa_header_key(rep, "verdict_reason"), "</code>",
                         "conclusion verdict reason");
        qa_check_pattern(ctx, section.data, "<b>说明：</b><code>", qa_header_key(rep, "side_effect_note"),
                         "</code>", "conclusion side_effect note");
        qa_check_contains(ctx, section.data, qa_header_key(rep, "side_effect"), "conclusion side_effect token");
        qa_check_pattern(ctx, section.data, "<b>报告说明 data_note：</b>", qa_header_key(rep, "data_note"), "</p>",
                         "conclusion data_note");
    } else {
        qa_check_pattern(ctx, section.data, "<b>原因：</b><code>", qa_header_key(rep, "log_format_reason"),
                         "</code>", "conclusion log_format_reason");
        qa_check_contains(ctx, section.data, "<b>受控 A/B controlled_ab：</b>", "conclusion controlled label");
        qa_check_pattern(ctx, section.data, "<b>原因：</b><code>", qa_header_key(rep, "controlled_ab_reason"),
                         "</code>", "conclusion controlled_ab_reason");
        qa_check_contains(ctx, section.data, "硬件证据 hardware_evidence（仅本地日志字段一致性）：",
                          "conclusion hardware label");
        qa_check_pattern(ctx, section.data, "<b>原因：</b><code>", qa_header_key(rep, "hardware_evidence_reason"),
                         "</code>", "conclusion hardware reason");
        qa_check_pattern(ctx, section.data, "<b>说明：</b><code>", qa_header_key(rep, "side_effect_note"),
                         "</code>", "conclusion side_effect note");
        qa_check_pattern(ctx, section.data, "<b>报告说明 data_note：</b>", qa_header_key(rep, "data_note"), "</p>",
                         "conclusion data_note");
    }
    if (rep->kind == QA_HTML_KIND_TRACE) {
        qa_check_contains(ctx, section.data, "仅本地日志字段一致性", "conclusion hardware boundary");
    }
    qa_buf_free(&section);
}

static void qa_check_report_frozen_counts(qa_ctx *ctx, const char *html, const qa_report *rep,
                                          size_t img_count)
{
    size_t expected_images = 0u;
    size_t i;

    if (rep->kind == QA_HTML_KIND_IMAGE) {
        for (i = 0u; i < rep->crop_count; ++i) {
            size_t k;
            for (k = 0u; k < 4u; ++k) {
                expected_images += rep->crops[i].available[k] ? 1u : 0u;
            }
        }
        QA_CHECK(ctx, img_count == expected_images, "embedded img count expected %lu got %lu",
                 (unsigned long)expected_images, (unsigned long)img_count);
        QA_CHECK(ctx, qa_count_substr(html, "该图不可用") == (size_t)(rep->crop_count * 4u) - expected_images,
                 "missing image placeholders count expected %lu got %lu",
                 (unsigned long)((size_t)(rep->crop_count * 4u) - expected_images),
                 (unsigned long)qa_count_substr(html, "该图不可用"));
    } else {
        QA_CHECK(ctx, img_count == 0u, "trace report embedded %lu images", (unsigned long)img_count);
    }
}

int qa_html_check_report(qa_ctx *ctx, const char *html, size_t len, const qa_report *report,
                         const qa_html_case_expect *frozen, const char *const *forbidden_paths,
                         size_t forbidden_count)
{
    size_t img_count = 0u;
    size_t img_bytes = 0u;
    size_t i;

    if (ctx == NULL || html == NULL || report == NULL) {
        return -1;
    }
    qa_check_document_internal(ctx, html, len, forbidden_paths, forbidden_count, &img_count, &img_bytes);
    (void)img_bytes;
    qa_check_header(ctx, html, len, report);
    qa_check_conclusion(ctx, html, report);
    qa_check_benefit_cards(ctx, html, len, report);
    qa_check_metrics_table(ctx, html, len, report);
    qa_check_crops(ctx, html, len, report, &img_count);
    qa_check_missing_evidence(ctx, html, len, report);
    qa_check_raw_fields(ctx, html, report);
    qa_check_references(ctx, html, report);
    qa_check_report_frozen_counts(ctx, html, report, img_count);
    qa_check_frozen(ctx, report, frozen);
    for (i = 0u; i < report->crop_count; ++i) {
        size_t k;
        for (k = 0u; k < 4u; ++k) {
            QA_CHECK(ctx, strstr(html, report->crops[i].refs[k]) == NULL,
                     "HTML leaks crop reference path %s", report->crops[i].refs[k]);
        }
    }
    return 0;
}
