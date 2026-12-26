#include "qa_trace_util.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <direct.h>
#include <process.h>
#define QT_MKDIR_ONE(path) _mkdir(path)
#define QT_CHDIR(path) _chdir(path)
#define QT_GETCWD(buf, size) _getcwd((buf), (int)(size))
#define QT_RMDIR(path) _rmdir(path)
#define QT_UNLINK(path) _unlink(path)
#else
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#define QT_MKDIR_ONE(path) mkdir((path), 0755)
#define QT_CHDIR(path) chdir(path)
#define QT_GETCWD(buf, size) getcwd((buf), (size))
#define QT_RMDIR(path) rmdir(path)
#define QT_UNLINK(path) unlink(path)
#endif

/* ------------------------------------------------------------------------- */
/* Buffers and lines                                                         */
/* ------------------------------------------------------------------------- */

void qt_buf_init(qt_buf *buf)
{
    buf->data = NULL;
    buf->len = 0u;
    buf->cap = 0u;
}

void qt_buf_free(qt_buf *buf)
{
    if (buf != NULL) {
        free(buf->data);
        buf->data = NULL;
        buf->len = 0u;
        buf->cap = 0u;
    }
}

static int qt_buf_reserve(qt_buf *buf, size_t extra)
{
    size_t need;
    size_t cap;
    char *grown;

    if (buf == NULL) {
        return -1;
    }
    if (extra > (size_t)-1 - buf->len - 1u) {
        return -1;
    }
    need = buf->len + extra + 1u;
    if (need <= buf->cap) {
        return 0;
    }
    cap = buf->cap > 0u ? buf->cap : 64u;
    while (cap < need) {
        if (cap > ((size_t)-1) / 2u) {
            cap = need;
            break;
        }
        cap *= 2u;
    }
    grown = (char *)realloc(buf->data, cap);
    if (grown == NULL) {
        return -1;
    }
    buf->data = grown;
    buf->cap = cap;
    return 0;
}

int qt_buf_append_n(qt_buf *buf, const char *text, size_t len)
{
    if (buf == NULL || (text == NULL && len != 0u)) {
        return -1;
    }
    if (qt_buf_reserve(buf, len) != 0) {
        return -1;
    }
    if (len > 0u) {
        memcpy(buf->data + buf->len, text, len);
        buf->len += len;
    }
    buf->data[buf->len] = '\0';
    return 0;
}

int qt_buf_append(qt_buf *buf, const char *text)
{
    return qt_buf_append_n(buf, text, text != NULL ? strlen(text) : 0u);
}

int qt_buf_append_char(qt_buf *buf, char c)
{
    return qt_buf_append_n(buf, &c, 1u);
}

int qt_buf_appendf(qt_buf *buf, const char *fmt, ...)
{
    va_list args;
    va_list copy;
    int needed;
    size_t old_len;

    if (buf == NULL || fmt == NULL) {
        return -1;
    }
    old_len = buf->len;
    va_start(args, fmt);
    va_copy(copy, args);
    needed = vsnprintf(NULL, 0, fmt, copy);
    va_end(copy);
    if (needed < 0) {
        va_end(args);
        return -1;
    }
    if (qt_buf_reserve(buf, (size_t)needed) != 0) {
        va_end(args);
        return -1;
    }
    (void)vsnprintf(buf->data + old_len, (size_t)needed + 1u, fmt, args);
    va_end(args);
    buf->len = old_len + (size_t)needed;
    return 0;
}

void qt_lines_init(qt_lines *lines)
{
    lines->items = NULL;
    lines->count = 0u;
    lines->cap = 0u;
}

void qt_lines_free(qt_lines *lines)
{
    size_t i;

    if (lines == NULL) {
        return;
    }
    for (i = 0u; i < lines->count; ++i) {
        free(lines->items[i]);
    }
    free(lines->items);
    lines->items = NULL;
    lines->count = 0u;
    lines->cap = 0u;
}

static int qt_lines_push(qt_lines *lines, const char *text)
{
    char *copy;
    char **grown;
    size_t cap;

    if (lines == NULL || text == NULL) {
        return -1;
    }
    if (lines->count == lines->cap) {
        cap = lines->cap > 0u ? lines->cap * 2u : 16u;
        grown = (char **)realloc(lines->items, cap * sizeof(char *));
        if (grown == NULL) {
            return -1;
        }
        lines->items = grown;
        lines->cap = cap;
    }
    copy = qt_strdup(text);
    if (copy == NULL) {
        return -1;
    }
    lines->items[lines->count++] = copy;
    return 0;
}

int qt_lines_from_text(const char *text, qt_lines *out)
{
    const char *p;
    const char *start;

    qt_lines_init(out);
    if (text == NULL) {
        return 0;
    }
    p = text;
    start = text;
    while (*p != '\0') {
        if (*p == '\n') {
            size_t len = (size_t)(p - start);
            char *line;
            if (len > 0u && start[len - 1u] == '\r') {
                --len;
            }
            line = (char *)malloc(len + 1u);
            if (line == NULL) {
                qt_lines_free(out);
                return -1;
            }
            memcpy(line, start, len);
            line[len] = '\0';
            if (qt_lines_push(out, line) != 0) {
                free(line);
                qt_lines_free(out);
                return -1;
            }
            free(line);
            start = p + 1;
        }
        ++p;
    }
    if (start < p) {
        size_t len = (size_t)(p - start);
        char *line;
        if (len > 0u && start[len - 1u] == '\r') {
            --len;
        }
        line = (char *)malloc(len + 1u);
        if (line == NULL) {
            qt_lines_free(out);
            return -1;
        }
        memcpy(line, start, len);
        line[len] = '\0';
        if (qt_lines_push(out, line) != 0) {
            free(line);
            qt_lines_free(out);
            return -1;
        }
        free(line);
    }
    return 0;
}

int qt_lines_to_text(const qt_lines *lines, qt_buf *out)
{
    size_t i;

    qt_buf_init(out);
    for (i = 0u; i < lines->count; ++i) {
        if (qt_buf_append(out, lines->items[i]) != 0 || qt_buf_append_char(out, '\n') != 0) {
            qt_buf_free(out);
            return -1;
        }
    }
    if (out->data == NULL) {
        if (qt_buf_append(out, "") != 0) {
            return -1;
        }
    }
    return 0;
}

int qt_lines_set(qt_lines *lines, size_t index, const char *text)
{
    char *copy;

    if (lines == NULL || index >= lines->count) {
        return -1;
    }
    copy = qt_strdup(text);
    if (copy == NULL) {
        return -1;
    }
    free(lines->items[index]);
    lines->items[index] = copy;
    return 0;
}

int qt_lines_insert(qt_lines *lines, size_t index, const char *text)
{
    char *copy;
    char **grown;
    size_t cap;

    if (lines == NULL || index > lines->count) {
        return -1;
    }
    copy = qt_strdup(text);
    if (copy == NULL) {
        return -1;
    }
    if (lines->count == lines->cap) {
        cap = lines->cap > 0u ? lines->cap * 2u : 16u;
        grown = (char **)realloc(lines->items, cap * sizeof(char *));
        if (grown == NULL) {
            free(copy);
            return -1;
        }
        lines->items = grown;
        lines->cap = cap;
    }
    if (index < lines->count) {
        memmove(&lines->items[index + 1u], &lines->items[index], (lines->count - index) * sizeof(char *));
    }
    lines->items[index] = copy;
    ++lines->count;
    return 0;
}

int qt_lines_remove(qt_lines *lines, size_t index)
{
    if (lines == NULL || index >= lines->count) {
        return -1;
    }
    free(lines->items[index]);
    if (index + 1u < lines->count) {
        memmove(&lines->items[index], &lines->items[index + 1u], (lines->count - index - 1u) * sizeof(char *));
    }
    --lines->count;
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Strings / numbers                                                         */
/* ------------------------------------------------------------------------- */

char *qt_strdup(const char *s)
{
    size_t len;
    char *out;

    if (s == NULL) {
        return NULL;
    }
    len = strlen(s);
    out = (char *)malloc(len + 1u);
    if (out != NULL) {
        memcpy(out, s, len + 1u);
    }
    return out;
}

void qt_trim(char *s)
{
    char *start;
    size_t len;

    if (s == NULL) {
        return;
    }
    start = s;
    while (*start != '\0' && isspace((unsigned char)*start)) {
        ++start;
    }
    if (start != s) {
        memmove(s, start, strlen(start) + 1u);
    }
    len = strlen(s);
    while (len > 0u && isspace((unsigned char)s[len - 1u])) {
        s[--len] = '\0';
    }
}

int qt_str_contains(const char *haystack, const char *needle)
{
    return haystack != NULL && needle != NULL && strstr(haystack, needle) != NULL;
}

int qt_double_is_finite(double value)
{
    return value == value && value <= 1.7976931348623157e308 && value >= -1.7976931348623157e308;
}

double qt_abs_d(double value)
{
    return value < 0.0 ? -value : value;
}

int qt_parse_double_strict(const char *text, double *out)
{
    const char *p;
    const char *scan;
    char *endp = NULL;
    double value;

    if (text == NULL) {
        return 0;
    }
    p = text;
    while (*p != '\0' && isspace((unsigned char)*p)) {
        ++p;
    }
    if (*p == '\0') {
        return 0;
    }
    /* Reject nan/inf/hex spellings explicitly. */
    if (!((*p >= '0' && *p <= '9') || *p == '+' || *p == '-' || *p == '.')) {
        return 0;
    }
    for (scan = p; *scan != '\0'; ++scan) {
        if (*scan == 'x' || *scan == 'X' || *scan == 'p' || *scan == 'P' || *scan == 'i' ||
            *scan == 'I' || *scan == 'n' || *scan == 'N') {
            return 0;
        }
    }
    errno = 0;
    value = strtod(p, &endp);
    if (endp == p || endp == NULL) {
        return 0;
    }
    while (*endp != '\0' && isspace((unsigned char)*endp)) {
        ++endp;
    }
    if (*endp != '\0' || !qt_double_is_finite(value)) {
        return 0;
    }
    if (out != NULL) {
        *out = value;
    }
    return 1;
}

int qt_parse_u64_strict(const char *text, uint64_t *out)
{
    const char *p;
    uint64_t value = 0u;
    int digits = 0;

    if (text == NULL) {
        return 0;
    }
    p = text;
    while (*p != '\0' && isspace((unsigned char)*p)) {
        ++p;
    }
    if (*p == '\0') {
        return 0;
    }
    while (*p >= '0' && *p <= '9') {
        unsigned int d = (unsigned int)(*p - '0');
        if (value > (UINT64_MAX - d) / 10u) {
            return 0;
        }
        value = value * 10u + d;
        ++digits;
        ++p;
    }
    if (digits == 0) {
        return 0;
    }
    while (*p != '\0' && isspace((unsigned char)*p)) {
        ++p;
    }
    if (*p != '\0') {
        return 0;
    }
    if (out != NULL) {
        *out = value;
    }
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Paths and files                                                           */
/* ------------------------------------------------------------------------- */

int qt_path_is_absolute(const char *path)
{
    if (path == NULL || path[0] == '\0') {
        return 0;
    }
    if (path[0] == '/' || path[0] == '\\') {
        return 1;
    }
    if (((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) && path[1] == ':') {
        return 1;
    }
    return 0;
}

int qt_path_is_safe_relative(const char *path)
{
    const char *p;

    if (path == NULL || path[0] == '\0' || qt_path_is_absolute(path)) {
        return 0;
    }
    if (strchr(path, ':') != NULL) {
        return 0;
    }
    if (strcmp(path, "..") == 0 || strncmp(path, "../", 3) == 0 || strncmp(path, "..\\", 3) == 0) {
        return 0;
    }
    for (p = path; *p != '\0'; ++p) {
        if (*p == '\\') {
            if (p[1] == '.' && p[2] == '.') {
                return 0;
            }
        }
        if (*p == '/' && p[1] == '.' && p[2] == '.' && (p[3] == '\0' || p[3] == '/' || p[3] == '\\')) {
            return 0;
        }
    }
    return 1;
}

const char *qt_basename(const char *path)
{
    const char *base;
    const char *p;

    if (path == NULL) {
        return "";
    }
    base = path;
    for (p = path; *p != '\0'; ++p) {
        if (*p == '/' || *p == '\\') {
            base = p + 1;
        }
    }
    return base;
}

int qt_dirname(const char *path, char *out, size_t out_size)
{
    const char *slash;
    size_t len;

    if (path == NULL || out == NULL || out_size == 0u) {
        return -1;
    }
    slash = NULL;
    {
        const char *p;
        for (p = path; *p != '\0'; ++p) {
            if (*p == '/' || *p == '\\') {
                slash = p;
            }
        }
    }
    if (slash == NULL) {
        if (out_size < 2u) {
            return -1;
        }
        out[0] = '.';
        out[1] = '\0';
        return 0;
    }
    len = (size_t)(slash - path);
    if (len == 0u) {
        len = 1u;
    }
    if (len + 1u > out_size) {
        return -1;
    }
    memcpy(out, path, len);
    out[len] = '\0';
    return 0;
}

int qt_path_join(char *out, size_t out_size, const char *a, const char *b)
{
    size_t la;
    size_t lb;
    int need_sep;

    if (out == NULL || out_size == 0u || a == NULL || b == NULL) {
        return -1;
    }
    if (a[0] == '\0') {
        if (strlen(b) >= out_size) {
            return -1;
        }
        memcpy(out, b, strlen(b) + 1u);
        return 0;
    } else if (b[0] == '\0') {
        if (strlen(a) >= out_size) {
            return -1;
        }
        memcpy(out, a, strlen(a) + 1u);
        return 0;
    } else {
        la = strlen(a);
        lb = strlen(b);
        need_sep = !(a[la - 1u] == '/' || a[la - 1u] == '\\');
        if (la + (size_t)need_sep + lb + 1u > out_size) {
            return -1;
        }
        memmove(out, a, la);
        if (need_sep) {
            out[la++] = '/';
        }
        memmove(out + la, b, lb + 1u);
        return 0;
    }
}

int qt_getcwd(char *out, size_t out_size)
{
    if (out == NULL || out_size == 0u) {
        return -1;
    }
    return QT_GETCWD(out, out_size) != NULL ? 0 : -1;
}

int qt_make_absolute(const char *path, char *out, size_t out_size)
{
    char cwd[QT_PATH_MAX];

    if (path == NULL || out == NULL || out_size == 0u || path[0] == '\0') {
        return -1;
    }
    if (qt_path_is_absolute(path)) {
        if (strlen(path) >= out_size) {
            return -1;
        }
        memcpy(out, path, strlen(path) + 1u);
        return 0;
    }
    if (qt_getcwd(cwd, sizeof(cwd)) != 0) {
        return -1;
    }
    return qt_path_join(out, out_size, cwd, path);
}

int qt_file_exists(const char *path)
{
    struct stat st;
    return path != NULL && stat(path, &st) == 0 && (st.st_mode & S_IFREG) != 0;
}

int qt_dir_exists(const char *path)
{
    struct stat st;
    return path != NULL && stat(path, &st) == 0 && (st.st_mode & S_IFDIR) != 0;
}

static int qt_ensure_dir_single(const char *path, char *err, size_t err_size)
{
    struct stat st;

    if (stat(path, &st) == 0) {
        if ((st.st_mode & S_IFDIR) != 0) {
            return 0;
        }
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "'%s' exists and is not a directory", path);
        }
        return -1;
    }
    if (QT_MKDIR_ONE(path) != 0) {
        if (stat(path, &st) == 0 && (st.st_mode & S_IFDIR) != 0) {
            return 0;
        }
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "cannot create directory '%s'", path);
        }
        return -1;
    }
    return 0;
}

int qt_ensure_dir(const char *path, char *err, size_t err_size)
{
    char tmp[QT_PATH_MAX];
    size_t len;
    size_t i;

    if (path == NULL) {
        return -1;
    }
    len = strlen(path);
    if (len == 0u || len >= sizeof(tmp)) {
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "directory path empty or too long");
        }
        return -1;
    }
    memcpy(tmp, path, len + 1u);
    for (i = 1u; i < len; ++i) {
        if (tmp[i] == '/' || tmp[i] == '\\') {
            char saved;
            if (tmp[i - 1u] == ':' || tmp[i - 1u] == '/' || tmp[i - 1u] == '\\') {
                continue;
            }
            saved = tmp[i];
            tmp[i] = '\0';
            if (qt_ensure_dir_single(tmp, err, err_size) != 0) {
                return -1;
            }
            tmp[i] = saved;
        }
    }
    return qt_ensure_dir_single(tmp, err, err_size);
}

int qt_remove_file(const char *path, char *err, size_t err_size)
{
    struct stat st;

    if (path == NULL) {
        return -1;
    }
    if (stat(path, &st) != 0) {
        return 0;
    }
    if (QT_UNLINK(path) != 0) {
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "cannot remove file '%s' (errno %d)", path, errno);
        }
        return -1;
    }
    return 0;
}

int qt_remove_tree(const char *path, char *err, size_t err_size)
{
    struct stat st;
    DIR *dir;
    struct dirent *entry;

    if (path == NULL || path[0] == '\0') {
        return 0;
    }
    if (stat(path, &st) != 0) {
        return 0;
    }
    if ((st.st_mode & S_IFDIR) == 0) {
        return qt_remove_file(path, err, err_size);
    }
    dir = opendir(path);
    if (dir == NULL) {
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "cannot list directory '%s'", path);
        }
        return -1;
    }
    while ((entry = readdir(dir)) != NULL) {
        char child[QT_PATH_MAX];
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        if (qt_path_join(child, sizeof(child), path, entry->d_name) != 0) {
            closedir(dir);
            if (err != NULL && err_size > 0u) {
                (void)snprintf(err, err_size, "path too long removing '%s'", path);
            }
            return -1;
        }
        if (qt_remove_tree(child, err, err_size) != 0) {
            closedir(dir);
            return -1;
        }
    }
    closedir(dir);
    if (QT_RMDIR(path) != 0) {
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "cannot remove directory '%s' (errno %d)", path, errno);
        }
        return -1;
    }
    return 0;
}

int qt_fresh_dir(const char *path, char *err, size_t err_size)
{
    char abs_path[QT_PATH_MAX];
    char cwd[QT_PATH_MAX];

    if (path == NULL || path[0] == '\0') {
        return -1;
    }
    if (qt_make_absolute(path, abs_path, sizeof(abs_path)) != 0) {
        return -1;
    }
    if (qt_getcwd(cwd, sizeof(cwd)) != 0) {
        return -1;
    }
    /* Safety: never recursively delete the working directory/root or a path
     * that is not clearly inside it. Test work dirs are build/<...>/work. */
    if (strcmp(abs_path, cwd) == 0 || strlen(abs_path) <= 3u) {
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "refusing to clean unsafe path '%s'", abs_path);
        }
        return -1;
    }
    if (qt_remove_tree(abs_path, err, err_size) != 0) {
        return -1;
    }
    return qt_ensure_dir(abs_path, err, err_size);
}

int qt_read_text(const char *path, char **out, size_t *out_len, char *err, size_t err_size)
{
    FILE *fp;
    long size;
    size_t got;
    char *buf;

    if (out != NULL) {
        *out = NULL;
    }
    if (out_len != NULL) {
        *out_len = 0u;
    }
    fp = fopen(path, "rb");
    if (fp == NULL) {
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "cannot open '%s' for reading", path);
        }
        return -1;
    }
    if (fseek(fp, 0, SEEK_END) != 0) {
        (void)fclose(fp);
        return -1;
    }
    size = ftell(fp);
    if (size < 0) {
        (void)fclose(fp);
        return -1;
    }
    if (fseek(fp, 0, SEEK_SET) != 0) {
        (void)fclose(fp);
        return -1;
    }
    buf = (char *)malloc((size_t)size + 1u);
    if (buf == NULL) {
        (void)fclose(fp);
        return -1;
    }
    got = fread(buf, 1u, (size_t)size, fp);
    (void)fclose(fp);
    if (got != (size_t)size) {
        free(buf);
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "short read on '%s'", path);
        }
        return -1;
    }
    buf[got] = '\0';
    if (out != NULL) {
        *out = buf;
    }
    if (out_len != NULL) {
        *out_len = got;
    }
    if (out == NULL) {
        free(buf);
    }
    return 0;
}

int qt_write_text(const char *path, const char *text, char *err, size_t err_size)
{
    FILE *fp;
    size_t len;
    size_t wrote;

    fp = fopen(path, "wb");
    if (fp == NULL) {
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "cannot open '%s' for writing", path);
        }
        return -1;
    }
    len = strlen(text);
    wrote = len > 0u ? fwrite(text, 1u, len, fp) : 0u;
    if (wrote != len || fclose(fp) != 0) {
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "cannot write '%s'", path);
        }
        return -1;
    }
    return 0;
}

int qt_copy_file(const char *src, const char *dst, char *err, size_t err_size)
{
    FILE *in;
    FILE *out;
    unsigned char chunk[4096];
    size_t got;

    in = fopen(src, "rb");
    if (in == NULL) {
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "cannot open '%s' for reading", src);
        }
        return -1;
    }
    out = fopen(dst, "wb");
    if (out == NULL) {
        (void)fclose(in);
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "cannot open '%s' for writing", dst);
        }
        return -1;
    }
    while ((got = fread(chunk, 1u, sizeof(chunk), in)) > 0u) {
        if (fwrite(chunk, 1u, got, out) != got) {
            (void)fclose(in);
            (void)fclose(out);
            if (err != NULL && err_size > 0u) {
                (void)snprintf(err, err_size, "short write copying '%s'", dst);
            }
            return -1;
        }
    }
    if (ferror(in)) {
        (void)fclose(in);
        (void)fclose(out);
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "read error copying '%s'", src);
        }
        return -1;
    }
    (void)fclose(in);
    if (fclose(out) != 0) {
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "cannot close '%s'", dst);
        }
        return -1;
    }
    return 0;
}

int qt_copy_dir(const char *src, const char *dst, char *err, size_t err_size)
{
    DIR *dir;
    struct dirent *entry;

    if (qt_ensure_dir(dst, err, err_size) != 0) {
        return -1;
    }
    dir = opendir(src);
    if (dir == NULL) {
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "cannot list directory '%s'", src);
        }
        return -1;
    }
    while ((entry = readdir(dir)) != NULL) {
        char sp[QT_PATH_MAX];
        char dp[QT_PATH_MAX];
        struct stat st;
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        if (qt_path_join(sp, sizeof(sp), src, entry->d_name) != 0 ||
            qt_path_join(dp, sizeof(dp), dst, entry->d_name) != 0) {
            closedir(dir);
            if (err != NULL && err_size > 0u) {
                (void)snprintf(err, err_size, "path too long copying '%s'", src);
            }
            return -1;
        }
        if (stat(sp, &st) != 0) {
            closedir(dir);
            if (err != NULL && err_size > 0u) {
                (void)snprintf(err, err_size, "cannot inspect '%s'", sp);
            }
            return -1;
        }
        if ((st.st_mode & S_IFDIR) != 0) {
            if (qt_copy_dir(sp, dp, err, err_size) != 0) {
                closedir(dir);
                return -1;
            }
        } else if ((st.st_mode & S_IFREG) != 0) {
            if (qt_copy_file(sp, dp, err, err_size) != 0) {
                closedir(dir);
                return -1;
            }
        }
    }
    closedir(dir);
    return 0;
}

int qt_ensure_parent_dir(const char *file_path, char *err, size_t err_size)
{
    char dir[QT_PATH_MAX];
    if (qt_dirname(file_path, dir, sizeof(dir)) != 0) {
        return -1;
    }
    if (strcmp(dir, ".") == 0) {
        return 0;
    }
    return qt_ensure_dir(dir, err, err_size);
}

/* ------------------------------------------------------------------------- */
/* Recursive discovery                                                       */
/* ------------------------------------------------------------------------- */

static int qt_ends_with_ini(const char *name)
{
    size_t len = strlen(name);
    return len >= 4u && (name[len - 4u] == '.' && (name[len - 3u] == 'i' || name[len - 3u] == 'I') &&
                         (name[len - 2u] == 'n' || name[len - 2u] == 'N') &&
                         (name[len - 1u] == 'i' || name[len - 1u] == 'I'));
}

static int qt_find_manifests_rec(const char *root, char paths[][QT_PATH_MAX], size_t max_paths, size_t *count,
                                 char *err, size_t err_size)
{
    DIR *dir = opendir(root);
    struct dirent *entry;

    if (dir == NULL) {
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "cannot list directory '%s'", root);
        }
        return -1;
    }
    while ((entry = readdir(dir)) != NULL) {
        char child[QT_PATH_MAX];
        struct stat st;
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        if (qt_path_join(child, sizeof(child), root, entry->d_name) != 0) {
            closedir(dir);
            return -1;
        }
        if (stat(child, &st) != 0) {
            continue;
        }
        if ((st.st_mode & S_IFDIR) != 0) {
            if (qt_find_manifests_rec(child, paths, max_paths, count, err, err_size) != 0) {
                closedir(dir);
                return -1;
            }
        } else if ((st.st_mode & S_IFREG) != 0 && qt_ends_with_ini(entry->d_name)) {
            if (*count >= max_paths) {
                closedir(dir);
                if (err != NULL && err_size > 0u) {
                    (void)snprintf(err, err_size, "too many .ini manifests under '%s'", root);
                }
                return -1;
            }
            if (strlen(child) >= QT_PATH_MAX) {
                closedir(dir);
                return -1;
            }
            memcpy(paths[*count], child, strlen(child) + 1u);
            ++(*count);
        }
    }
    closedir(dir);
    return 0;
}

static int qt_cmp_paths(const void *a, const void *b)
{
    return strcmp((const char *)a, (const char *)b);
}

int qt_find_manifests(const char *root, char paths[][QT_PATH_MAX], size_t max_paths, size_t *out_count,
                      char *err, size_t err_size)
{
    size_t count = 0u;

    if (out_count != NULL) {
        *out_count = 0u;
    }
    if (root == NULL || !qt_dir_exists(root)) {
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "directory '%s' does not exist", root != NULL ? root : "(null)");
        }
        return -1;
    }
    if (qt_find_manifests_rec(root, paths, max_paths, &count, err, err_size) != 0) {
        return -1;
    }
    if (count > 1u) {
        qsort(paths, count, sizeof(paths[0]), qt_cmp_paths);
    }
    if (out_count != NULL) {
        *out_count = count;
    }
    return 0;
}

static int qt_find_dir_rec(const char *root, const char *name, char *out, size_t out_size, int *found,
                           char *err, size_t err_size)
{
    DIR *dir = opendir(root);
    struct dirent *entry;

    if (dir == NULL) {
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "cannot list directory '%s'", root);
        }
        return -1;
    }
    while ((entry = readdir(dir)) != NULL) {
        char child[QT_PATH_MAX];
        struct stat st;
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        if (qt_path_join(child, sizeof(child), root, entry->d_name) != 0) {
            closedir(dir);
            return -1;
        }
        if (stat(child, &st) != 0 || (st.st_mode & S_IFDIR) == 0) {
            continue;
        }
        if (strcmp(entry->d_name, name) == 0) {
            if (*found) {
                closedir(dir);
                if (err != NULL && err_size > 0u) {
                    (void)snprintf(err, err_size, "duplicate directory named '%s' under '%s'", name, root);
                }
                return -1;
            }
            if (strlen(child) >= out_size) {
                closedir(dir);
                return -1;
            }
            memcpy(out, child, strlen(child) + 1u);
            *found = 1;
        }
        if (qt_find_dir_rec(child, name, out, out_size, found, err, err_size) != 0) {
            closedir(dir);
            return -1;
        }
    }
    closedir(dir);
    return 0;
}

int qt_find_dir_by_name(const char *root, const char *name, char *out, size_t out_size, char *err,
                        size_t err_size)
{
    int found = 0;
    if (qt_find_dir_rec(root, name, out, out_size, &found, err, err_size) != 0) {
        return -1;
    }
    return found ? 1 : 0;
}

/* ------------------------------------------------------------------------- */
/* Process execution                                                         */
/* ------------------------------------------------------------------------- */

int qt_spawn(const char *exe, const char *const args[], char *err, size_t err_size)
{
    const char *argv[16];
    size_t n = 0u;
    size_t i;

    if (exe == NULL || exe[0] == '\0') {
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "empty executable path");
        }
        return -1;
    }
    argv[n++] = exe;
    if (args != NULL) {
        for (i = 0u; args[i] != NULL && n + 1u < sizeof(argv) / sizeof(argv[0]); ++i) {
            argv[n++] = args[i];
        }
    }
    argv[n] = NULL;
    (void)printf("run:");
    for (i = 0u; i < n; ++i) {
        (void)printf(" \"%s\"", argv[i]);
    }
    (void)printf("\n");
    (void)fflush(stdout);
#if defined(_WIN32)
    {
        char native[QT_PATH_MAX];
        size_t len = strlen(exe);
        intptr_t rc;
        if (len >= sizeof(native)) {
            if (err != NULL && err_size > 0u) {
                (void)snprintf(err, err_size, "executable path too long");
            }
            return -1;
        }
        for (i = 0u; i <= len; ++i) {
            native[i] = exe[i] == '/' ? '\\' : exe[i];
        }
        rc = _spawnv(_P_WAIT, native, argv);
        if (rc < 0) {
            if (err != NULL && err_size > 0u) {
                (void)snprintf(err, err_size, "spawn failed for '%s' (errno %d)", exe, errno);
            }
            return -1;
        }
        return (int)rc;
    }
#else
    {
        pid_t pid = fork();
        if (pid < 0) {
            if (err != NULL && err_size > 0u) {
                (void)snprintf(err, err_size, "fork failed");
            }
            return -1;
        }
        if (pid == 0) {
            execv(exe, (char *const *)(uintptr_t)argv);
            _exit(127);
        } else {
            int status = 0;
            if (waitpid(pid, &status, 0) < 0) {
                if (err != NULL && err_size > 0u) {
                    (void)snprintf(err, err_size, "waitpid failed");
                }
                return -1;
            }
            if (WIFEXITED(status)) {
                return WEXITSTATUS(status);
            }
            return -1;
        }
    }
#endif
}

int qt_run_generator(const char *exe, const char *out_dir, char *err, size_t err_size)
{
    const char *args[3];
    int rc;

    args[0] = "--out";
    args[1] = out_dir;
    args[2] = NULL;
    rc = qt_spawn(exe, args, err, err_size);
    if (rc < 0) {
        return -1;
    }
    if (rc != 0) {
        if (err != NULL && err_size > 0u) {
            (void)snprintf(err, err_size, "isp_eval_synth_trace exited with code %d", rc);
        }
        return -1;
    }
    return 0;
}

int qt_run_trace_cli(const char *cli, const char *manifest, const char *out_dir, char *err, size_t err_size)
{
    const char *args[7];
    int rc;

    args[0] = "trace";
    args[1] = "--manifest";
    args[2] = manifest;
    args[3] = "--out";
    args[4] = out_dir;
    args[5] = NULL;
    rc = qt_spawn(cli, args, err, err_size);
    if (rc < 0) {
        return -1;
    }
    return rc;
}

/* ------------------------------------------------------------------------- */
/* INI helpers                                                               */
/* ------------------------------------------------------------------------- */

static void qt_section_name_from_line(const char *line, char *out, size_t out_size)
{
    const char *start;
    const char *end;
    size_t len;

    out[0] = '\0';
    start = line;
    while (*start != '\0' && isspace((unsigned char)*start)) {
        ++start;
    }
    if (*start != '[') {
        return;
    }
    ++start;
    end = strchr(start, ']');
    if (end == NULL) {
        return;
    }
    len = (size_t)(end - start);
    if (len >= out_size) {
        len = out_size - 1u;
    }
    memcpy(out, start, len);
    out[len] = '\0';
    qt_trim(out);
}

static int qt_find_section_range(const qt_lines *lines, const char *section, size_t *start_out,
                                 size_t *end_out)
{
    char name[QT_INI_NAME_MAX];
    size_t i;
    for (i = 0u; i < lines->count; ++i) {
        const char *p = lines->items[i];
        while (*p != '\0' && isspace((unsigned char)*p)) {
            ++p;
        }
        if (*p != '[') {
            continue;
        }
        qt_section_name_from_line(lines->items[i], name, sizeof(name));
        if (strcmp(name, section) == 0) {
            size_t j;
            for (j = i + 1u; j < lines->count; ++j) {
                const char *q = lines->items[j];
                while (*q != '\0' && isspace((unsigned char)*q)) {
                    ++q;
                }
                if (*q == '[') {
                    break;
                }
            }
            *start_out = i + 1u;
            *end_out = j;
            return 1;
        }
    }
    return 0;
}

int qt_ini_get_value(const char *text, const char *section, const char *key, char *out, size_t out_size)
{
    qt_lines lines;
    size_t start = 0u;
    size_t end = 0u;
    size_t i;
    int found = 0;

    if (out != NULL && out_size > 0u) {
        out[0] = '\0';
    }
    if (text == NULL || section == NULL || key == NULL || out == NULL || out_size == 0u) {
        return -1;
    }
    if (qt_lines_from_text(text, &lines) != 0) {
        return -1;
    }
    if (!qt_find_section_range(&lines, section, &start, &end)) {
        qt_lines_free(&lines);
        return 0;
    }
    for (i = start; i < end; ++i) {
        const char *p = lines.items[i];
        const char *eq;
        char lhs[128];
        size_t llen;
        const char *v;
        while (*p != '\0' && isspace((unsigned char)*p)) {
            ++p;
        }
        if (*p == '#' || *p == ';' || *p == '\0') {
            continue;
        }
        eq = strchr(p, '=');
        if (eq == NULL) {
            continue;
        }
        llen = (size_t)(eq - p);
        while (llen > 0u && isspace((unsigned char)p[llen - 1u])) {
            --llen;
        }
        if (llen >= sizeof(lhs)) {
            continue;
        }
        memcpy(lhs, p, llen);
        lhs[llen] = '\0';
        if (strcmp(lhs, key) != 0) {
            continue;
        }
        v = eq + 1;
        while (*v != '\0' && isspace((unsigned char)*v)) {
            ++v;
        }
        if (strlen(v) >= out_size) {
            qt_lines_free(&lines);
            return -1;
        }
        memcpy(out, v, strlen(v) + 1u);
        qt_trim(out);
        found = 1;
        break;
    }
    qt_lines_free(&lines);
    return found;
}

int qt_ini_section_names(const char *text, char names[][QT_INI_NAME_MAX], size_t max_names, size_t *out_count)
{
    qt_lines lines;
    size_t i;
    size_t count = 0u;

    if (out_count != NULL) {
        *out_count = 0u;
    }
    if (text == NULL) {
        return 0;
    }
    if (qt_lines_from_text(text, &lines) != 0) {
        return -1;
    }
    for (i = 0u; i < lines.count; ++i) {
        const char *p = lines.items[i];
        char name[QT_INI_NAME_MAX];
        while (*p != '\0' && isspace((unsigned char)*p)) {
            ++p;
        }
        if (*p != '[') {
            continue;
        }
        qt_section_name_from_line(lines.items[i], name, sizeof(name));
        if (name[0] == '\0') {
            continue;
        }
        if (count >= max_names) {
            qt_lines_free(&lines);
            return -1;
        }
        memcpy(names[count], name, strlen(name) + 1u);
        ++count;
    }
    qt_lines_free(&lines);
    if (out_count != NULL) {
        *out_count = count;
    }
    return 0;
}

int qt_ini_set_value(qt_lines *lines, const char *section, const char *key, const char *value)
{
    size_t start = 0u;
    size_t end = 0u;
    size_t i;
    qt_buf line;

    if (lines == NULL || section == NULL || key == NULL || value == NULL) {
        return -1;
    }
    if (!qt_find_section_range(lines, section, &start, &end)) {
        return -1;
    }
    qt_buf_init(&line);
    if (qt_buf_appendf(&line, "%s = %s", key, value) != 0) {
        qt_buf_free(&line);
        return -1;
    }
    for (i = start; i < end; ++i) {
        const char *p = lines->items[i];
        const char *eq;
        char lhs[128];
        size_t llen;
        while (*p != '\0' && isspace((unsigned char)*p)) {
            ++p;
        }
        if (*p == '#' || *p == ';') {
            continue;
        }
        eq = strchr(p, '=');
        if (eq == NULL) {
            continue;
        }
        llen = (size_t)(eq - p);
        while (llen > 0u && isspace((unsigned char)p[llen - 1u])) {
            --llen;
        }
        if (llen >= sizeof(lhs)) {
            continue;
        }
        memcpy(lhs, p, llen);
        lhs[llen] = '\0';
        if (strcmp(lhs, key) == 0) {
            int rc = qt_lines_set(lines, i, line.data);
            qt_buf_free(&line);
            return rc;
        }
    }
    /* Key absent in section: insert before next section/end. */
    {
        int rc = qt_lines_insert(lines, end, line.data);
        qt_buf_free(&line);
        return rc;
    }
}

int qt_ini_remove_section(qt_lines *lines, const char *section)
{
    size_t start = 0u;
    size_t end = 0u;
    size_t sec_line;

    if (lines == NULL || section == NULL) {
        return -1;
    }
    if (!qt_find_section_range(lines, section, &start, &end)) {
        return 0;
    }
    sec_line = start - 1u;
    while (end > sec_line + 1u) {
        if (qt_lines_remove(lines, sec_line + 1u) != 0) {
            return -1;
        }
        --end;
    }
    return qt_lines_remove(lines, sec_line) == 0 ? 1 : -1;
}

int qt_ini_remove_sections_prefix(qt_lines *lines, const char *prefix)
{
    char names[64][QT_INI_NAME_MAX];
    size_t count = 0u;
    size_t i;
    int removed = 0;
    qt_buf text;

    if (lines == NULL || prefix == NULL) {
        return -1;
    }
    if (qt_lines_to_text(lines, &text) != 0) {
        return -1;
    }
    if (qt_ini_section_names(text.data, names, 64u, &count) != 0) {
        qt_buf_free(&text);
        return -1;
    }
    qt_buf_free(&text);
    for (i = 0u; i < count; ++i) {
        if (strncmp(names[i], prefix, strlen(prefix)) == 0) {
            int rc = qt_ini_remove_section(lines, names[i]);
            if (rc < 0) {
                return -1;
            }
            removed += rc;
        }
    }
    return removed;
}

/* ------------------------------------------------------------------------- */
/* CSV line helpers                                                          */
/* ------------------------------------------------------------------------- */

int qt_csv_parse_line(const char *line, qt_csv_fields *out)
{
    const char *p = line;
    size_t count = 0u;

    if (line == NULL || out == NULL) {
        return -1;
    }
    out->count = 0u;
    if (strlen(line) > 0u && line[strlen(line) - 1u] == '\r') {
        /* Caller normally strips CR; tolerate by stopping at CR below. */
    }
    for (;;) {
        size_t used = 0u;
        int in_quotes = 0;
        if (count >= QT_CSV_MAX_FIELDS) {
            return -1;
        }
        while (*p != '\0') {
            char c = *p;
            if (in_quotes) {
                if (c == '"') {
                    if (p[1] == '"') {
                        if (used + 1u >= QT_CSV_FIELD_MAX) {
                            return -1;
                        }
                        out->fields[count][used++] = '"';
                        p += 2;
                        continue;
                    }
                    in_quotes = 0;
                    ++p;
                    continue;
                }
                if (used + 1u >= QT_CSV_FIELD_MAX) {
                    return -1;
                }
                out->fields[count][used++] = c;
                ++p;
                continue;
            }
            if (c == '"' && used == 0u) {
                in_quotes = 1;
                ++p;
                continue;
            }
            if (c == ',') {
                break;
            }
            if (c == '\r' || c == '\n') {
                break;
            }
            if (used + 1u >= QT_CSV_FIELD_MAX) {
                return -1;
            }
            out->fields[count][used++] = c;
            ++p;
        }
        if (in_quotes) {
            return -1;
        }
        out->fields[count][used] = '\0';
        ++count;
        if (*p == ',') {
            ++p;
            continue;
        }
        break;
    }
    out->count = count;
    return 0;
}

static int qt_csv_field_needs_quotes(const char *text)
{
    const char *p;
    for (p = text; *p != '\0'; ++p) {
        if (*p == ',' || *p == '"' || *p == '\r' || *p == '\n') {
            return 1;
        }
    }
    return 0;
}

int qt_csv_format_line(const qt_csv_fields *in, qt_buf *out)
{
    size_t i;

    qt_buf_init(out);
    for (i = 0u; i < in->count; ++i) {
        const char *p = in->fields[i];
        if (i > 0u && qt_buf_append_char(out, ',') != 0) {
            qt_buf_free(out);
            return -1;
        }
        if (!qt_csv_field_needs_quotes(p)) {
            if (qt_buf_append(out, p) != 0) {
                qt_buf_free(out);
                return -1;
            }
        } else {
            if (qt_buf_append_char(out, '"') != 0) {
                qt_buf_free(out);
                return -1;
            }
            while (*p != '\0') {
                if (*p == '"') {
                    if (qt_buf_append(out, "\"\"") != 0) {
                        qt_buf_free(out);
                        return -1;
                    }
                } else if (qt_buf_append_char(out, *p) != 0) {
                    qt_buf_free(out);
                    return -1;
                }
                ++p;
            }
            if (qt_buf_append_char(out, '"') != 0) {
                qt_buf_free(out);
                return -1;
            }
        }
    }
    if (out->data == NULL && qt_buf_append(out, "") != 0) {
        return -1;
    }
    return 0;
}

int qt_csv_col_index(const qt_csv_fields *header, const char *name)
{
    size_t i;

    if (header == NULL || name == NULL) {
        return -1;
    }
    for (i = 0u; i < header->count; ++i) {
        if (strcmp(header->fields[i], name) == 0) {
            return (int)i;
        }
    }
    return -1;
}
