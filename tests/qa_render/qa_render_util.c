#include "qa_render_util.h"

#include "qa_util.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <direct.h>
#define QR_RMDIR(path) _rmdir(path)
#else
#include <unistd.h>
#define QR_RMDIR(path) rmdir(path)
#endif

typedef struct qr_tb {
    char *buf;
    size_t len;
    size_t cap;
    int failed;
} qr_tb;

static void tb_init(qr_tb *tb, size_t initial)
{
    tb->cap = initial < 256u ? 256u : initial;
    tb->buf = (char *)malloc(tb->cap);
    tb->len = 0;
    tb->failed = tb->buf == NULL;
    if (tb->buf != NULL) {
        tb->buf[0] = '\0';
    }
}

static void tb_append(qr_tb *tb, const char *s, size_t n)
{
    if (tb->failed) {
        return;
    }
    if (tb->len + n + 1u > tb->cap) {
        size_t next = tb->cap;
        char *grown;
        while (next < tb->len + n + 1u) {
            next *= 2u;
        }
        grown = (char *)realloc(tb->buf, next);
        if (grown == NULL) {
            tb->failed = 1;
            return;
        }
        tb->buf = grown;
        tb->cap = next;
    }
    memcpy(tb->buf + tb->len, s, n);
    tb->len += n;
    tb->buf[tb->len] = '\0';
}

static void tb_append_str(qr_tb *tb, const char *s)
{
    tb_append(tb, s, strlen(s));
}

static int is_ws(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static size_t trim_span(const char *s, size_t len, size_t *start_out)
{
    size_t start = 0;
    while (start < len && is_ws(s[start])) {
        ++start;
    }
    while (len > start && is_ws(s[len - 1u])) {
        --len;
    }
    *start_out = start;
    return len - start;
}

int qr_path_is_absolute(const char *path)
{
    if (path == NULL || path[0] == '\0') {
        return 0;
    }
    if (path[0] == '/' || path[0] == '\\') {
        return 1;
    }
    return ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) && path[1] == ':';
}

int qr_relative_path_is_safe(const char *path)
{
    if (path == NULL || path[0] == '\0' || qr_path_is_absolute(path)) {
        return 0;
    }
    if (strchr(path, ':') != NULL) {
        return 0;
    }
    if (strncmp(path, "..", 2) == 0) {
        return 0;
    }
    return 1;
}

int qr_dirname(const char *path, char *out, size_t out_size)
{
    size_t i, len, last_sep = (size_t)-1;
    if (path == NULL || out == NULL || out_size == 0u || path[0] == '\0') {
        return -1;
    }
    len = strlen(path);
    for (i = 0; i < len; ++i) {
        if (path[i] == '/' || path[i] == '\\') {
            last_sep = i;
        }
    }
    if (last_sep == (size_t)-1) {
        if (out_size < 2u) {
            return -1;
        }
        out[0] = '.';
        out[1] = '\0';
        return 0;
    }
    if (last_sep == 0u) {
        last_sep = 1u;
    }
    if (last_sep + 1u > out_size) {
        return -1;
    }
    memcpy(out, path, last_sep);
    out[last_sep] = '\0';
    return 0;
}

int qr_remove_tree(const char *path)
{
    struct stat st;
    if (path == NULL || path[0] == '\0') {
        return 0;
    }
    if (stat(path, &st) != 0) {
        return errno == ENOENT ? 0 : -1;
    }
    if (!S_ISDIR(st.st_mode)) {
        return remove(path) == 0 ? 0 : -1;
    }
    {
        DIR *dir = opendir(path);
        struct dirent *entry;
        if (dir == NULL) {
            return -1;
        }
        while ((entry = readdir(dir)) != NULL) {
            char child[QR_PATH_MAX];
            if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
                continue;
            }
            if (qa_path_join(child, sizeof(child), path, entry->d_name) != 0 || qr_remove_tree(child) != 0) {
                closedir(dir);
                return -1;
            }
        }
        closedir(dir);
    }
    return QR_RMDIR(path) == 0 ? 0 : -1;
}

int qr_fresh_dir(const char *path, char *err, size_t err_size)
{
    if (qr_remove_tree(path) != 0) {
        if (err && err_size) {
            (void)snprintf(err, err_size, "cannot clean directory '%s'", path);
        }
        return -1;
    }
    return qa_ensure_dir(path, err, err_size);
}

int qr_ensure_parent_dir(const char *file_path, char *err, size_t err_size)
{
    char parent[QR_PATH_MAX];
    if (qr_dirname(file_path, parent, sizeof(parent)) != 0) {
        if (err && err_size) {
            (void)snprintf(err, err_size, "cannot resolve parent of '%s'", file_path);
        }
        return -1;
    }
    return qa_ensure_dir(parent, err, err_size);
}

int qr_delete_file(const char *path, char *err, size_t err_size)
{
    if (remove(path) != 0 && errno != ENOENT) {
        if (err && err_size) {
            (void)snprintf(err, err_size, "cannot delete '%s' (errno %d)", path, errno);
        }
        return -1;
    }
    return 0;
}

int qr_read_text_file(const char *path, char **out, size_t *out_size, char *err, size_t err_size)
{
    unsigned char *data = NULL;
    size_t size = 0;
    if (out != NULL) {
        *out = NULL;
    }
    if (out_size != NULL) {
        *out_size = 0;
    }
    if (qa_read_file(path, &data, &size, err, err_size) != 0) {
        return -1;
    }
    if (memchr(data, '\0', size) != NULL) {
        free(data);
        if (err && err_size) {
            (void)snprintf(err, err_size, "text file '%s' contains NUL byte", path);
        }
        return -1;
    }
    if (out != NULL) {
        *out = (char *)data;
    } else {
        free(data);
    }
    if (out_size != NULL) {
        *out_size = size;
    }
    return 0;
}

int qr_write_text(const char *path, const char *text, char *err, size_t err_size)
{
    if (qr_ensure_parent_dir(path, err, err_size) != 0) {
        return -1;
    }
    return qa_write_file(path, text, strlen(text), err, err_size);
}

int qr_write_ppm(const char *path, uint32_t width, uint32_t height, const unsigned char *rgb, char *err,
                 size_t err_size)
{
    unsigned char *ppm = NULL;
    size_t ppm_size = 0;
    int rc;
    if (qr_ensure_parent_dir(path, err, err_size) != 0) {
        return -1;
    }
    if (qa_ppm_build(width, height, rgb, &ppm, &ppm_size, err, err_size) != 0) {
        return -1;
    }
    rc = qa_write_file(path, ppm, ppm_size, err, err_size);
    free(ppm);
    return rc;
}

int qr_truncate_one_byte(const char *path, char *err, size_t err_size)
{
    unsigned char *data = NULL;
    size_t size = 0;
    int rc;
    if (qa_read_file(path, &data, &size, err, err_size) != 0) {
        return -1;
    }
    if (size == 0u) {
        free(data);
        if (err && err_size) {
            (void)snprintf(err, err_size, "cannot truncate empty file '%s'", path);
        }
        return -1;
    }
    rc = qa_write_file(path, data, size - 1u, err, err_size);
    free(data);
    return rc;
}

static int find_manifests_recursive(const char *dir_path, char paths[][QR_PATH_MAX], size_t max_paths,
                                    size_t *count, int depth, char *err, size_t err_size)
{
    DIR *dir;
    struct dirent *entry;
    if (depth > 8) {
        if (err && err_size) {
            (void)snprintf(err, err_size, "manifest scan depth exceeded under '%s'", dir_path);
        }
        return -1;
    }
    dir = opendir(dir_path);
    if (dir == NULL) {
        if (err && err_size) {
            (void)snprintf(err, err_size, "cannot list directory '%s'", dir_path);
        }
        return -1;
    }
    while ((entry = readdir(dir)) != NULL) {
        char full[QR_PATH_MAX];
        struct stat st;
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        if (qa_path_join(full, sizeof(full), dir_path, entry->d_name) != 0) {
            closedir(dir);
            if (err && err_size) {
                (void)snprintf(err, err_size, "path too long under '%s'", dir_path);
            }
            return -1;
        }
        if (stat(full, &st) != 0) {
            closedir(dir);
            if (err && err_size) {
                (void)snprintf(err, err_size, "cannot stat '%s'", full);
            }
            return -1;
        }
        if (S_ISDIR(st.st_mode)) {
            if (find_manifests_recursive(full, paths, max_paths, count, depth + 1, err, err_size) != 0) {
                closedir(dir);
                return -1;
            }
        } else if (S_ISREG(st.st_mode) && strcmp(entry->d_name, "manifest.ini") == 0) {
            if (*count >= max_paths) {
                closedir(dir);
                if (err && err_size) {
                    (void)snprintf(err, err_size, "more than %lu manifest.ini files",
                                   (unsigned long)max_paths);
                }
                return -1;
            }
            memcpy(paths[*count], full, strlen(full) + 1u);
            ++(*count);
        }
    }
    closedir(dir);
    return 0;
}

static int cmp_paths(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

int qr_find_manifests(const char *root, char paths[][QR_PATH_MAX], size_t max_paths, size_t *out_count,
                      char *err, size_t err_size)
{
    size_t count = 0;
    if (out_count != NULL) {
        *out_count = 0;
    }
    if (find_manifests_recursive(root, paths, max_paths, &count, 0, err, err_size) != 0) {
        return -1;
    }
    if (count > 1u) {
        qsort(paths, count, sizeof(paths[0]), cmp_paths);
    }
    if (out_count != NULL) {
        *out_count = count;
    }
    return 0;
}

static int parse_section_header(const char *p, size_t raw_len, char *header, size_t cap)
{
    size_t len = raw_len;
    size_t start = 0, tlen;
    if (len > 0u && p[len - 1u] == '\r') {
        --len;
    }
    tlen = trim_span(p, len, &start);
    if (tlen < 2u || p[start] != '[' || p[start + tlen - 1u] != ']') {
        return 0;
    }
    {
        size_t hlen = tlen - 2u;
        size_t hstart = 0;
        hlen = trim_span(p + start + 1u, hlen, &hstart);
        if (hlen >= cap) {
            hlen = cap - 1u;
        }
        memcpy(header, p + start + 1u + hstart, hlen);
        header[hlen] = '\0';
    }
    return 1;
}

int qr_raw_manifest_value(const char *text, const char *section, const char *key, char *out, size_t out_size)
{
    const char *p = text;
    int in_section = 0;
    int found = 0;
    char result[1024];
    result[0] = '\0';
    while (p != NULL && *p != '\0') {
        const char *nl = strchr(p, '\n');
        size_t raw_len = nl != NULL ? (size_t)(nl - p) : strlen(p);
        size_t len = raw_len;
        size_t start = 0;
        size_t tlen;
        if (len > 0u && p[len - 1u] == '\r') {
            --len;
        }
        tlen = trim_span(p, len, &start);
        if (tlen == 0u || p[start] == '#') {
            /* skip */
        } else if (tlen >= 2u && p[start] == '[' && p[start + tlen - 1u] == ']') {
            char sec[128];
            size_t slen = tlen - 2u;
            size_t sstart = 0;
            slen = trim_span(p + start + 1u, slen, &sstart);
            if (slen >= sizeof(sec)) {
                slen = sizeof(sec) - 1u;
            }
            memcpy(sec, p + start + 1u + sstart, slen);
            sec[slen] = '\0';
            in_section = strcmp(sec, section) == 0;
        } else if (in_section) {
            const char *line = p + start;
            const char *eq = (const char *)memchr(line, '=', tlen);
            if (eq != NULL) {
                size_t ks = 0, vs = 0;
                size_t klen_trim = trim_span(line, (size_t)(eq - line), &ks);
                size_t vlen_trim = trim_span(eq + 1, tlen - (size_t)(eq + 1 - line), &vs);
                if (klen_trim == strlen(key) && memcmp(line + ks, key, klen_trim) == 0) {
                    if (found || vlen_trim >= sizeof(result)) {
                        return -1;
                    }
                    memcpy(result, eq + 1 + vs, vlen_trim);
                    result[vlen_trim] = '\0';
                    found = 1;
                }
            }
        }
        p = nl != NULL ? nl + 1 : NULL;
    }
    if (!found) {
        return 0;
    }
    if (out == NULL || out_size == 0u || strlen(result) >= out_size) {
        return -1;
    }
    memcpy(out, result, strlen(result) + 1u);
    return 1;
}

static int line_key_matches(const char *line, size_t len, const char *key)
{
    const char *eq;
    if (len == 0u) {
        return 0;
    }
    eq = (const char *)memchr(line, '=', len);
    if (eq == NULL) {
        return 0;
    }
    {
        size_t ks = 0;
        size_t kl = trim_span(line, (size_t)(eq - line), &ks);
        return kl == strlen(key) && memcmp(line + ks, key, kl) == 0;
    }
}

int qr_manifest_edit_value(const char *src, const char *section, const char *key, const char *new_value,
                           char **out)
{
    qr_tb tb;
    const char *p = src;
    int in_section = 0, found = 0;
    if (src == NULL || section == NULL || key == NULL || new_value == NULL || out == NULL) {
        return -1;
    }
    tb_init(&tb, strlen(src) + 128u);
    while (p != NULL && *p != '\0') {
        const char *nl = strchr(p, '\n');
        size_t raw_len = nl != NULL ? (size_t)(nl - p) : strlen(p);
        size_t len = raw_len;
        int had_cr = 0;
        size_t start = 0, tlen;
        if (len > 0u && p[len - 1u] == '\r') {
            had_cr = 1;
            --len;
        }
        tlen = trim_span(p, len, &start);
        if (tlen >= 2u && p[start] == '[' && p[start + tlen - 1u] == ']') {
            char sec[128];
            size_t slen = tlen - 2u;
            size_t sstart = 0;
            slen = trim_span(p + start + 1u, slen, &sstart);
            if (slen >= sizeof(sec)) {
                slen = sizeof(sec) - 1u;
            }
            memcpy(sec, p + start + 1u + sstart, slen);
            sec[slen] = '\0';
            in_section = strcmp(sec, section) == 0;
        }
        if (in_section && line_key_matches(p, len, key)) {
            tb_append_str(&tb, key);
            tb_append_str(&tb, " = ");
            tb_append_str(&tb, new_value);
            if (had_cr) {
                tb_append_str(&tb, "\r");
            }
            if (nl != NULL) {
                tb_append_str(&tb, "\n");
            }
            ++found;
        } else {
            tb_append(&tb, p, nl != NULL ? raw_len + 1u : raw_len);
        }
        p = nl != NULL ? nl + 1 : NULL;
    }
    if (found != 1 || tb.failed) {
        free(tb.buf);
        return -1;
    }
    *out = tb.buf;
    return 0;
}

int qr_manifest_remove_section(const char *src, const char *section, char **out)
{
    qr_tb tb;
    const char *p = src;
    int skip = 0;
    size_t removed = 0;
    if (src == NULL || section == NULL || out == NULL) {
        return -1;
    }
    tb_init(&tb, strlen(src) + 16u);
    while (p != NULL && *p != '\0') {
        const char *nl = strchr(p, '\n');
        size_t raw_len = nl != NULL ? (size_t)(nl - p) : strlen(p);
        char header[128];
        if (parse_section_header(p, raw_len, header, sizeof(header))) {
            if (strcmp(header, section) == 0) {
                skip = 1;
                ++removed;
            } else {
                skip = 0;
            }
        }
        if (!skip) {
            tb_append(&tb, p, nl != NULL ? raw_len + 1u : raw_len);
        }
        p = nl != NULL ? nl + 1 : NULL;
    }
    if (removed != 1u || tb.failed) {
        free(tb.buf);
        return -1;
    }
    *out = tb.buf;
    return 0;
}

int qr_manifest_append_section(const char *src, const char *section_text, char **out)
{
    qr_tb tb;
    size_t len;
    if (src == NULL || section_text == NULL || out == NULL) {
        return -1;
    }
    len = strlen(src);
    tb_init(&tb, len + strlen(section_text) + 16u);
    tb_append(&tb, src, len);
    if (len > 0u && src[len - 1u] != '\n') {
        tb_append_str(&tb, "\n");
    }
    tb_append_str(&tb, "\n");
    tb_append_str(&tb, section_text);
    if (tb.failed) {
        free(tb.buf);
        return -1;
    }
    *out = tb.buf;
    return 0;
}

int qr_manifest_replace_with_invalid_ref(const char *src, const char *kind_name, char **out)
{
    char section[128];
    char block[320];
    char *removed = NULL;
    int rc;
    if (src == NULL || kind_name == NULL || out == NULL) {
        return -1;
    }
    (void)snprintf(section, sizeof(section), "ref.%s", kind_name);
    (void)snprintf(block, sizeof(block),
                   "[ref.%s]\nvalid = no\nreason = qa_render negative: reference marked invalid\n", kind_name);
    if (qr_manifest_remove_section(src, section, &removed) != 0) {
        return -1;
    }
    rc = qr_manifest_append_section(removed, block, out);
    free(removed);
    return rc;
}

int qr_manifest_has_section(const char *src, const char *section)
{
    const char *p = src;
    if (src == NULL || section == NULL) {
        return 0;
    }
    while (p != NULL && *p != '\0') {
        const char *nl = strchr(p, '\n');
        size_t raw_len = nl != NULL ? (size_t)(nl - p) : strlen(p);
        char header[128];
        if (parse_section_header(p, raw_len, header, sizeof(header)) && strcmp(header, section) == 0) {
            return 1;
        }
        p = nl != NULL ? nl + 1 : NULL;
    }
    return 0;
}

int qr_manifest_has_expected_verdict_comment(const char *text, char *out, size_t out_size)
{
    const char *p = text;
    if (out != NULL && out_size > 0u) {
        out[0] = '\0';
    }
    if (text == NULL) {
        return 0;
    }
    while (p != NULL && *p != '\0') {
        const char *nl = strchr(p, '\n');
        size_t len = nl != NULL ? (size_t)(nl - p) : strlen(p);
        size_t start = 0, tlen;
        if (len > 0u && p[len - 1u] == '\r') {
            --len;
        }
        tlen = trim_span(p, len, &start);
        if (tlen > 0u && p[start] == '#') {
            const char *line = p + start;
            const char *marker = "# expected_verdict:";
            size_t mlen = strlen(marker);
            if (tlen >= mlen && memcmp(line, marker, mlen) == 0) {
                size_t vs = 0;
                size_t vlen = trim_span(line + mlen, tlen - mlen, &vs);
                if (out != NULL && out_size > 0u) {
                    if (vlen >= out_size) {
                        vlen = out_size - 1u;
                    }
                    memcpy(out, line + mlen + vs, vlen);
                    out[vlen] = '\0';
                }
                return 1;
            }
        }
        p = nl != NULL ? nl + 1 : NULL;
    }
    return 0;
}
