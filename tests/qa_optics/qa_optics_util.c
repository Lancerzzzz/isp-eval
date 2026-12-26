#include "qa_optics_util.h"

#include "qa_util.h"

#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <direct.h>
#define QO_RMDIR(path) _rmdir(path)
#else
#include <unistd.h>
#define QO_RMDIR(path) rmdir(path)
#endif

typedef struct qo_tb {
    char *buf;
    size_t len;
    size_t cap;
    int failed;
} qo_tb;

static void tb_init(qo_tb *tb, size_t initial)
{
    tb->cap = initial < 256u ? 256u : initial;
    tb->buf = (char *)malloc(tb->cap);
    tb->len = 0;
    tb->failed = tb->buf == NULL;
    if (tb->buf != NULL) {
        tb->buf[0] = '\0';
    }
}

static void tb_append(qo_tb *tb, const char *s, size_t n)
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

static void tb_append_str(qo_tb *tb, const char *s)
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

int qo_path_is_absolute(const char *path)
{
    if (path == NULL || path[0] == '\0') {
        return 0;
    }
    if (path[0] == '/' || path[0] == '\\') {
        return 1;
    }
    return ((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) && path[1] == ':';
}

int qo_dirname(const char *path, char *out, size_t out_size)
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

int qo_remove_tree(const char *path)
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
            char child[QO_PATH_MAX];
            if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
                continue;
            }
            if (qa_path_join(child, sizeof(child), path, entry->d_name) != 0 || qo_remove_tree(child) != 0) {
                closedir(dir);
                return -1;
            }
        }
        closedir(dir);
    }
    return QO_RMDIR(path) == 0 ? 0 : -1;
}

int qo_fresh_dir(const char *path, char *err, size_t err_size)
{
    if (qo_remove_tree(path) != 0) {
        if (err && err_size) {
            (void)snprintf(err, err_size, "cannot clean directory '%s'", path);
        }
        return -1;
    }
    return qa_ensure_dir(path, err, err_size);
}

int qo_ensure_parent_dir(const char *file_path, char *err, size_t err_size)
{
    char parent[QO_PATH_MAX];
    if (qo_dirname(file_path, parent, sizeof(parent)) != 0) {
        if (err && err_size) {
            (void)snprintf(err, err_size, "cannot resolve parent of '%s'", file_path);
        }
        return -1;
    }
    return qa_ensure_dir(parent, err, err_size);
}

int qo_delete_file(const char *path, char *err, size_t err_size)
{
    if (remove(path) != 0) {
        if (err && err_size) {
            (void)snprintf(err, err_size, "cannot delete '%s' (errno %d)", path, errno);
        }
        return -1;
    }
    return 0;
}

static int find_manifests_recursive(const char *dir_path, char paths[][QO_PATH_MAX], size_t max_paths,
                                    size_t *count, int depth, char *err, size_t err_size)
{
    DIR *dir;
    struct dirent *entry;
    if (depth > 8) {
        if (err && err_size) (void)snprintf(err, err_size, "manifest scan depth exceeded under '%s'", dir_path);
        return -1;
    }
    dir = opendir(dir_path);
    if (dir == NULL) {
        if (err && err_size) (void)snprintf(err, err_size, "cannot list directory '%s'", dir_path);
        return -1;
    }
    while ((entry = readdir(dir)) != NULL) {
        char full[QO_PATH_MAX];
        struct stat st;
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        if (qa_path_join(full, sizeof(full), dir_path, entry->d_name) != 0) {
            closedir(dir);
            if (err && err_size) (void)snprintf(err, err_size, "path too long under '%s'", dir_path);
            return -1;
        }
        if (stat(full, &st) != 0) {
            closedir(dir);
            if (err && err_size) (void)snprintf(err, err_size, "cannot stat '%s'", full);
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
                if (err && err_size) (void)snprintf(err, err_size, "more than %lu manifest.ini files",
                                                    (unsigned long)max_paths);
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

int qo_find_manifests(const char *root, char paths[][QO_PATH_MAX], size_t max_paths, size_t *out_count,
                      char *err, size_t err_size)
{
    size_t count = 0;
    if (out_count != NULL) *out_count = 0;
    if (find_manifests_recursive(root, paths, max_paths, &count, 0, err, err_size) != 0) {
        return -1;
    }
    if (count > 1u) {
        qsort(paths, count, sizeof(paths[0]), cmp_paths);
    }
    if (out_count != NULL) *out_count = count;
    return 0;
}

int qo_raw_manifest_value(const char *text, const char *section, const char *key, char *out, size_t out_size)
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
        if (len > 0u && p[len - 1u] == '\r') --len;
        tlen = trim_span(p, len, &start);
        if (tlen == 0u || p[start] == '#') {
            /* skip */
        } else if (tlen >= 2u && p[start] == '[' && p[start + tlen - 1u] == ']') {
            char sec[128];
            size_t slen = tlen - 2u;
            size_t sstart = 0;
            slen = trim_span(p + start + 1u, slen, &sstart);
            if (slen >= sizeof(sec)) slen = sizeof(sec) - 1u;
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
                    if (found || vlen_trim >= sizeof(result)) return -1;
                    memcpy(result, eq + 1 + vs, vlen_trim);
                    result[vlen_trim] = '\0';
                    found = 1;
                }
            }
        }
        p = nl != NULL ? nl + 1 : NULL;
    }
    if (!found) return 0;
    if (out == NULL || out_size == 0u || strlen(result) >= out_size) return -1;
    memcpy(out, result, strlen(result) + 1u);
    return 1;
}

static int line_key_matches(const char *line, size_t len, const char *key)
{
    const char *eq;
    if (len == 0u) return 0;
    eq = (const char *)memchr(line, '=', len);
    if (eq == NULL) return 0;
    {
        size_t ks = 0;
        size_t kl = trim_span(line, (size_t)(eq - line), &ks);
        return kl == strlen(key) && memcmp(line + ks, key, kl) == 0;
    }
}

int qo_manifest_edit_value(const char *src, const char *section, const char *key, const char *new_value,
                           char **out)
{
    qo_tb tb;
    const char *p = src;
    int in_section = 0, found = 0;
    if (src == NULL || section == NULL || key == NULL || new_value == NULL || out == NULL) return -1;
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
            if (slen >= sizeof(sec)) slen = sizeof(sec) - 1u;
            memcpy(sec, p + start + 1u + sstart, slen);
            sec[slen] = '\0';
            in_section = strcmp(sec, section) == 0;
        }
        if (in_section && line_key_matches(p, len, key)) {
            tb_append_str(&tb, key);
            tb_append_str(&tb, " = ");
            tb_append_str(&tb, new_value);
            if (had_cr) tb_append_str(&tb, "\r");
            if (nl != NULL) tb_append_str(&tb, "\n");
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

static int parse_section_header(const char *p, size_t raw_len, char *header, size_t cap)
{
    size_t len = raw_len;
    size_t start = 0, tlen;
    if (len > 0u && p[len - 1u] == '\r') --len;
    tlen = trim_span(p, len, &start);
    if (tlen < 2u || p[start] != '[' || p[start + tlen - 1u] != ']') return 0;
    {
        size_t hlen = tlen - 2u;
        size_t hstart = 0;
        hlen = trim_span(p + start + 1u, hlen, &hstart);
        if (hlen >= cap) hlen = cap - 1u;
        memcpy(header, p + start + 1u + hstart, hlen);
        header[hlen] = '\0';
    }
    return 1;
}

int qo_manifest_remove_sections_by_role(const char *src, const isp_eval_manifest *manifest,
                                        isp_eval_roi_role role, char **out, size_t *removed_out)
{
    qo_tb tb;
    const char *p = src;
    int skip = 0;
    size_t removed = 0, expected = 0, i;
    if (src == NULL || manifest == NULL || out == NULL) return -1;
    for (i = 0; i < manifest->roi_count; ++i) {
        if (manifest->rois[i].role == role) ++expected;
    }
    if (expected == 0u) return -1;
    tb_init(&tb, strlen(src) + 16u);
    while (p != NULL && *p != '\0') {
        const char *nl = strchr(p, '\n');
        size_t raw_len = nl != NULL ? (size_t)(nl - p) : strlen(p);
        char header[128];
        if (parse_section_header(p, raw_len, header, sizeof(header))) {
            int match = 0;
            if (strncmp(header, "roi.", 4u) == 0) {
                for (i = 0; i < manifest->roi_count; ++i) {
                    char candidate[128];
                    if (manifest->rois[i].role != role) continue;
                    (void)snprintf(candidate, sizeof(candidate), "roi.%s", manifest->rois[i].name);
                    if (strcmp(header, candidate) == 0) {
                        match = 1;
                        break;
                    }
                }
            }
            if (match) {
                skip = 1;
                ++removed;
            } else {
                skip = 0;
            }
        }
        if (!skip) tb_append(&tb, p, nl != NULL ? raw_len + 1u : raw_len);
        p = nl != NULL ? nl + 1 : NULL;
    }
    if (removed == 0u || removed != expected || tb.failed) {
        free(tb.buf);
        return -1;
    }
    *out = tb.buf;
    if (removed_out != NULL) *removed_out = removed;
    return 0;
}

int qo_manifest_remove_section(const char *src, const char *section, char **out)
{
    qo_tb tb;
    const char *p = src;
    int skip = 0;
    size_t removed = 0;
    if (src == NULL || section == NULL || out == NULL) return -1;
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
        if (!skip) tb_append(&tb, p, nl != NULL ? raw_len + 1u : raw_len);
        p = nl != NULL ? nl + 1 : NULL;
    }
    if (removed != 1u || tb.failed) {
        free(tb.buf);
        return -1;
    }
    *out = tb.buf;
    return 0;
}

int qo_manifest_toggle_arm_b_matrix(const char *src, char **out)
{
    char cur[32];
    const char *next;
    if (qo_raw_manifest_value(src, "arm_b", "matrix", cur, sizeof(cur)) != 1) return -1;
    if (strcmp(cur, "bt709") == 0) next = "bt601";
    else if (strcmp(cur, "bt601") == 0) next = "bt709";
    else return -1;
    return qo_manifest_edit_value(src, "arm_b", "matrix", next, out);
}

int qo_write_text(const char *path, const char *text, char *err, size_t err_size)
{
    return qa_write_file(path, text, strlen(text), err, err_size);
}
