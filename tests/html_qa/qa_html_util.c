#include "qa_html_util.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#if defined(_WIN32)
#include <direct.h>
#include <io.h>
#include <process.h>
#include <windows.h>
#define QA_MKDIR_ONE(path) _mkdir(path)
#define QA_RMDIR_ONE(path) _rmdir(path)
#define QA_UNLINK(path) _unlink(path)
#define QA_GETCWD(buf, size) _getcwd((buf), (int)(size))
#define QA_STAT _stat64
#else
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#define QA_MKDIR_ONE(path) mkdir((path), 0755)
#define QA_RMDIR_ONE(path) rmdir(path)
#define QA_UNLINK(path) unlink(path)
#define QA_GETCWD(buf, size) getcwd((buf), (size))
#define QA_STAT stat
#endif

void qa_ctx_init(qa_ctx *ctx, const char *name)
{
    if (ctx == NULL) {
        return;
    }
    ctx->name = name;
    ctx->checks = 0;
    ctx->failures = 0;
}

void qa_check_impl(qa_ctx *ctx, int cond, const char *file, int line, const char *fmt, ...)
{
    va_list args;

    if (ctx == NULL) {
        return;
    }
    ++ctx->checks;
    if (cond) {
        return;
    }
    ++ctx->failures;
    if (ctx->failures <= 40) {
        (void)printf("FAIL [%s] ", ctx->name != NULL ? ctx->name : "qa");
        va_start(args, fmt);
        (void)vprintf(fmt, args);
        va_end(args);
        (void)printf(" (%s:%d)\n", file, line);
        (void)fflush(stdout);
    } else if (ctx->failures == 41) {
        (void)printf("FAIL [%s] further failure details suppressed\n", ctx->name != NULL ? ctx->name : "qa");
        (void)fflush(stdout);
    }
}

int qa_ctx_finish(const qa_ctx *ctx)
{
    if (ctx == NULL) {
        return 1;
    }
    (void)printf("qa %s: %d checks, %d failures\n", ctx->name != NULL ? ctx->name : "qa", ctx->checks,
                 ctx->failures);
    (void)fflush(stdout);
    return ctx->failures == 0 ? 0 : 1;
}

/* ------------------------------------------------------------------------- */
/* Growable buffers and string lists                                         */
/* ------------------------------------------------------------------------- */

void qa_buf_init(qa_buf *buf)
{
    if (buf != NULL) {
        buf->data = NULL;
        buf->len = 0u;
        buf->cap = 0u;
        buf->oom = 0;
    }
}

void qa_buf_free(qa_buf *buf)
{
    if (buf == NULL) {
        return;
    }
    free(buf->data);
    buf->data = NULL;
    buf->len = 0u;
    buf->cap = 0u;
    buf->oom = 0;
}

static int qa_buf_reserve(qa_buf *buf, size_t extra)
{
    size_t need;
    size_t cap;
    char *next;

    if (buf == NULL) {
        return -1;
    }
    if (buf->oom) {
        return -1;
    }
    if (extra > (size_t)-1 - buf->len - 1u) {
        buf->oom = 1;
        return -1;
    }
    need = buf->len + extra + 1u;
    if (need <= buf->cap) {
        return 0;
    }
    cap = buf->cap == 0u ? 128u : buf->cap;
    while (cap < need) {
        if (cap > ((size_t)-1) / 2u) {
            cap = need;
            break;
        }
        cap *= 2u;
    }
    next = (char *)realloc(buf->data, cap);
    if (next == NULL) {
        buf->oom = 1;
        return -1;
    }
    buf->data = next;
    buf->cap = cap;
    return 0;
}

int qa_buf_append(qa_buf *buf, const char *data, size_t len)
{
    if (qa_buf_reserve(buf, len) != 0) {
        return -1;
    }
    if (len > 0u && data != NULL) {
        memcpy(buf->data + buf->len, data, len);
        buf->len += len;
    }
    buf->data[buf->len] = '\0';
    return 0;
}

int qa_buf_append_cstr(qa_buf *buf, const char *text)
{
    return qa_buf_append(buf, text, text != NULL ? strlen(text) : 0u);
}

int qa_buf_appendf(qa_buf *buf, const char *fmt, ...)
{
    va_list args;
    va_list copy;
    int needed;

    if (buf == NULL || fmt == NULL) {
        return -1;
    }
    va_start(args, fmt);
    va_copy(copy, args);
    needed = vsnprintf(NULL, 0u, fmt, copy);
    va_end(copy);
    if (needed < 0) {
        va_end(args);
        return -1;
    }
    if (qa_buf_reserve(buf, (size_t)needed) != 0) {
        va_end(args);
        return -1;
    }
    (void)vsnprintf(buf->data + buf->len, buf->cap - buf->len, fmt, args);
    va_end(args);
    buf->len += (size_t)needed;
    return 0;
}

int qa_buf_printf(qa_buf *buf, const char *fmt, ...)
{
    va_list args;
    va_list copy;
    int needed;

    if (buf == NULL || fmt == NULL) {
        return -1;
    }
    va_start(args, fmt);
    va_copy(copy, args);
    needed = vsnprintf(NULL, 0u, fmt, copy);
    va_end(copy);
    if (needed < 0) {
        va_end(args);
        return -1;
    }
    buf->len = 0u;
    if (qa_buf_reserve(buf, (size_t)needed) != 0) {
        va_end(args);
        return -1;
    }
    (void)vsnprintf(buf->data, buf->cap, fmt, args);
    va_end(args);
    buf->len = (size_t)needed;
    return 0;
}

char *qa_buf_detach(qa_buf *buf)
{
    char *data;

    if (buf == NULL) {
        return NULL;
    }
    data = buf->data;
    buf->data = NULL;
    buf->len = 0u;
    buf->cap = 0u;
    buf->oom = 0;
    return data;
}

void qa_strlist_free(qa_strlist *list)
{
    size_t i;

    if (list == NULL) {
        return;
    }
    for (i = 0u; i < list->count; ++i) {
        free(list->items[i]);
    }
    free(list->items);
    list->items = NULL;
    list->count = 0u;
    list->cap = 0u;
}

static int qa_strlist_push(qa_strlist *list, const char *text)
{
    char *copy;
    char **next;
    size_t cap;

    if (list->count == list->cap) {
        cap = list->cap == 0u ? 16u : list->cap * 2u;
        next = (char **)realloc(list->items, cap * sizeof(char *));
        if (next == NULL) {
            return -1;
        }
        list->items = next;
        list->cap = cap;
    }
    copy = (char *)malloc(strlen(text) + 1u);
    if (copy == NULL) {
        return -1;
    }
    memcpy(copy, text, strlen(text) + 1u);
    list->items[list->count++] = copy;
    return 0;
}

static int qa_cmp_strptr(const void *a, const void *b)
{
    const char *const *pa = (const char *const *)a;
    const char *const *pb = (const char *const *)b;
    return strcmp(*pa, *pb);
}

int qa_list_dir(const char *path, qa_strlist *out, int want_dirs, int want_files)
{
    DIR *dir;
    struct dirent *entry;

    if (path == NULL || out == NULL) {
        return -1;
    }
    out->items = NULL;
    out->count = 0u;
    out->cap = 0u;
    dir = opendir(path);
    if (dir == NULL) {
        return -1;
    }
    while ((entry = readdir(dir)) != NULL) {
        char joined[QA_HTML_PATH_MAX];
        struct QA_STAT st;
        int is_dir;

        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        if (qa_path_join(joined, sizeof(joined), path, entry->d_name) != 0) {
            (void)closedir(dir);
            qa_strlist_free(out);
            return -1;
        }
        if (QA_STAT(joined, &st) != 0) {
            continue;
        }
        is_dir = ((st.st_mode & S_IFMT) == S_IFDIR) ? 1 : 0;
        if ((is_dir && want_dirs) || (!is_dir && want_files)) {
            if (qa_strlist_push(out, entry->d_name) != 0) {
                (void)closedir(dir);
                qa_strlist_free(out);
                return -1;
            }
        }
    }
    (void)closedir(dir);
    if (out->count > 1u) {
        qsort(out->items, out->count, sizeof(char *), qa_cmp_strptr);
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Paths and files                                                           */
/* ------------------------------------------------------------------------- */

int qa_path_join(char *out, size_t out_cap, const char *a, const char *b)
{
    size_t la;

    if (out == NULL || out_cap == 0u || a == NULL || b == NULL) {
        return -1;
    }
    la = strlen(a);
    if (la > 0u && (a[la - 1u] == '/' || a[la - 1u] == '\\')) {
        if (snprintf(out, out_cap, "%s%s", a, b) >= (int)out_cap) {
            return -1;
        }
    } else {
        if (snprintf(out, out_cap, "%s/%s", a, b) >= (int)out_cap) {
            return -1;
        }
    }
    return 0;
}

int qa_path_is_file(const char *path)
{
    struct QA_STAT st;

    if (path == NULL || path[0] == '\0') {
        return 0;
    }
    if (QA_STAT(path, &st) != 0) {
        return 0;
    }
    return (st.st_mode & S_IFMT) == S_IFREG ? 1 : 0;
}

int qa_path_is_dir(const char *path)
{
    struct QA_STAT st;

    if (path == NULL || path[0] == '\0') {
        return 0;
    }
    if (QA_STAT(path, &st) != 0) {
        return 0;
    }
    return (st.st_mode & S_IFMT) == S_IFDIR ? 1 : 0;
}

int qa_make_absolute(const char *path, char *out, size_t out_cap)
{
    if (path == NULL || out == NULL || out_cap == 0u) {
        return -1;
    }
#if defined(_WIN32)
    if (_fullpath(out, path, out_cap) == NULL) {
        return -1;
    }
    return 0;
#else
    char cwd[QA_HTML_PATH_MAX];

    if (path[0] == '/') {
        if (strlen(path) + 1u > out_cap) {
            return -1;
        }
        memcpy(out, path, strlen(path) + 1u);
        return 0;
    }
    if (QA_GETCWD(cwd, sizeof(cwd)) == NULL) {
        return -1;
    }
    return qa_path_join(out, out_cap, cwd, path);
#endif
}

int qa_mkdir_p(const char *path)
{
    char tmp[QA_HTML_PATH_MAX];
    size_t len;
    size_t i;

    if (path == NULL || path[0] == '\0' || strlen(path) >= sizeof(tmp)) {
        return -1;
    }
    if (qa_path_is_dir(path)) {
        return 0;
    }
    memcpy(tmp, path, strlen(path) + 1u);
    len = strlen(tmp);
    while (len > 1u && (tmp[len - 1u] == '/' || tmp[len - 1u] == '\\')) {
        tmp[--len] = '\0';
    }
    for (i = 1u; i < len; ++i) {
        if (tmp[i] == '/' || tmp[i] == '\\') {
            char saved = tmp[i];
#if defined(_WIN32)
            if (i == 2u && tmp[1] == ':') {
                continue;
            }
#endif
            tmp[i] = '\0';
            if (!(strlen(tmp) == 0u || qa_path_is_dir(tmp))) {
                if (QA_MKDIR_ONE(tmp) != 0 && !qa_path_is_dir(tmp)) {
                    return -1;
                }
            }
            tmp[i] = saved;
        }
    }
    if (!qa_path_is_dir(tmp)) {
        if (QA_MKDIR_ONE(tmp) != 0 && !qa_path_is_dir(tmp)) {
            return -1;
        }
    }
    return 0;
}

int qa_remove_tree(const char *path)
{
    struct QA_STAT st;

    if (path == NULL || path[0] == '\0') {
        return 0;
    }
    if (QA_STAT(path, &st) != 0) {
        return 0;
    }
    if ((st.st_mode & S_IFMT) == S_IFDIR) {
        qa_strlist names;
        size_t i;

        if (qa_list_dir(path, &names, 1, 1) != 0) {
            return -1;
        }
        for (i = 0u; i < names.count; ++i) {
            char child[QA_HTML_PATH_MAX];
            if (qa_path_join(child, sizeof(child), path, names.items[i]) != 0) {
                qa_strlist_free(&names);
                return -1;
            }
            if (qa_remove_tree(child) != 0) {
                qa_strlist_free(&names);
                return -1;
            }
        }
        qa_strlist_free(&names);
        if (QA_RMDIR_ONE(path) != 0) {
            return -1;
        }
        return 0;
    }
    if (QA_UNLINK(path) != 0) {
        return -1;
    }
    return 0;
}

int qa_read_file(const char *path, char **data, size_t *size)
{
    FILE *fp;
    long length;
    char *buffer;
    size_t got;

    if (data == NULL) {
        return -1;
    }
    *data = NULL;
    if (size != NULL) {
        *size = 0u;
    }
    if (path == NULL) {
        return -1;
    }
    fp = fopen(path, "rb");
    if (fp == NULL) {
        return -1;
    }
    if (fseek(fp, 0L, SEEK_END) != 0) {
        (void)fclose(fp);
        return -1;
    }
    length = ftell(fp);
    if (length < 0L) {
        (void)fclose(fp);
        return -1;
    }
    if (fseek(fp, 0L, SEEK_SET) != 0) {
        (void)fclose(fp);
        return -1;
    }
    buffer = (char *)malloc((size_t)length + 1u);
    if (buffer == NULL) {
        (void)fclose(fp);
        return -1;
    }
    got = fread(buffer, 1u, (size_t)length, fp);
    if (got != (size_t)length || ferror(fp)) {
        free(buffer);
        (void)fclose(fp);
        return -1;
    }
    buffer[got] = '\0';
    (void)fclose(fp);
    *data = buffer;
    if (size != NULL) {
        *size = got;
    }
    return 0;
}

int qa_write_file(const char *path, const void *data, size_t size)
{
    FILE *fp;
    size_t written;
    int close_rc;

    if (path == NULL || (size > 0u && data == NULL)) {
        return -1;
    }
    fp = fopen(path, "wb");
    if (fp == NULL) {
        return -1;
    }
    written = size == 0u ? 0u : fwrite(data, 1u, size, fp);
    close_rc = fclose(fp);
    if (written != size || close_rc != 0) {
        return -1;
    }
    return 0;
}

int qa_copy_file(const char *src, const char *dst)
{
    char *data;
    size_t size;
    int rc;

    if (qa_read_file(src, &data, &size) != 0) {
        return -1;
    }
    rc = qa_write_file(dst, data, size);
    free(data);
    return rc;
}

int qa_copy_tree(const char *src, const char *dst)
{
    if (qa_path_is_file(src)) {
        return qa_copy_file(src, dst);
    }
    if (qa_path_is_dir(src)) {
        qa_strlist names;
        size_t i;

        if (qa_mkdir_p(dst) != 0) {
            return -1;
        }
        if (qa_list_dir(src, &names, 1, 1) != 0) {
            return -1;
        }
        for (i = 0u; i < names.count; ++i) {
            char s[QA_HTML_PATH_MAX];
            char d[QA_HTML_PATH_MAX];
            if (qa_path_join(s, sizeof(s), src, names.items[i]) != 0 ||
                qa_path_join(d, sizeof(d), dst, names.items[i]) != 0) {
                qa_strlist_free(&names);
                return -1;
            }
            if (qa_copy_tree(s, d) != 0) {
                qa_strlist_free(&names);
                return -1;
            }
        }
        qa_strlist_free(&names);
        return 0;
    }
    return -1;
}

int qa_file_size(const char *path, size_t *size)
{
    struct QA_STAT st;

    if (path == NULL || size == NULL) {
        return -1;
    }
    if (QA_STAT(path, &st) != 0) {
        return -1;
    }
    *size = (size_t)st.st_size;
    return 0;
}

int qa_files_equal(const char *a, const char *b)
{
    char *da;
    char *db;
    size_t sa;
    size_t sb;
    int equal;

    if (qa_read_file(a, &da, &sa) != 0) {
        return 0;
    }
    if (qa_read_file(b, &db, &sb) != 0) {
        free(da);
        return 0;
    }
    equal = sa == sb && (sa == 0u || memcmp(da, db, sa) == 0);
    free(da);
    free(db);
    return equal;
}

/* ------------------------------------------------------------------------- */
/* Real process execution                                                    */
/* ------------------------------------------------------------------------- */

void qa_proc_result_free(qa_proc_result *res)
{
    if (res == NULL) {
        return;
    }
    free(res->out);
    free(res->err);
    res->out = NULL;
    res->err = NULL;
    res->out_len = 0u;
    res->err_len = 0u;
    res->exit_code = -1;
}

static int qa_append_shell_quoted(qa_buf *cmd, const char *arg)
{
    if (arg == NULL) {
        return -1;
    }
    if (strchr(arg, '"') != NULL) {
        return -1;
    }
#if defined(_WIN32)
    if (qa_buf_append_cstr(cmd, "\"") != 0 || qa_buf_append_cstr(cmd, arg) != 0 ||
        qa_buf_append_cstr(cmd, "\"") != 0) {
        return -1;
    }
#else
    if (qa_buf_append_cstr(cmd, "\"") != 0) {
        return -1;
    }
    {
        const char *p;
        for (p = arg; *p != '\0'; ++p) {
            if (*p == '\\' || *p == '$' || *p == '`') {
                if (qa_buf_append(cmd, "\\", 1u) != 0) {
                    return -1;
                }
            }
            if (qa_buf_append(cmd, p, 1u) != 0) {
                return -1;
            }
        }
    }
    if (qa_buf_append_cstr(cmd, "\"") != 0) {
        return -1;
    }
#endif
    return 0;
}

int qa_run_process(qa_ctx *ctx, const char *const *argv, size_t argc, const char *workdir, const char *tag,
                   qa_proc_result *res)
{
    char work_abs[QA_HTML_PATH_MAX];
    char out_path[QA_HTML_PATH_MAX];
    char err_path[QA_HTML_PATH_MAX];
    char out_name[128];
    char err_name[128];
    qa_buf cmd;
    size_t i;
    int raw;

    if (res == NULL) {
        return -1;
    }
    memset(res, 0, sizeof(*res));
    res->exit_code = -1;
    if (argv == NULL || argc == 0u || argv[0] == NULL || workdir == NULL || tag == NULL) {
        return -1;
    }
    if (qa_make_absolute(workdir, work_abs, sizeof(work_abs)) != 0) {
        return -1;
    }
    if (snprintf(out_name, sizeof(out_name), ".qa_%s.out", tag) >= (int)sizeof(out_name) ||
        snprintf(err_name, sizeof(err_name), ".qa_%s.err", tag) >= (int)sizeof(err_name)) {
        return -1;
    }
    if (qa_path_join(out_path, sizeof(out_path), work_abs, out_name) != 0 ||
        qa_path_join(err_path, sizeof(err_path), work_abs, err_name) != 0) {
        return -1;
    }
    (void)remove(out_path);
    (void)remove(err_path);

    qa_buf_init(&cmd);
#if defined(_WIN32)
    if (qa_buf_append_cstr(&cmd, "\"") != 0) {
        qa_buf_free(&cmd);
        return -1;
    }
#endif
    for (i = 0u; i < argc; ++i) {
        if (i > 0u && qa_buf_append_cstr(&cmd, " ") != 0) {
            qa_buf_free(&cmd);
            return -1;
        }
        if (qa_append_shell_quoted(&cmd, argv[i]) != 0) {
            qa_buf_free(&cmd);
            return -1;
        }
    }
    if (qa_buf_append_cstr(&cmd, " > ") != 0 || qa_append_shell_quoted(&cmd, out_path) != 0 ||
        qa_buf_append_cstr(&cmd, " 2> ") != 0 || qa_append_shell_quoted(&cmd, err_path) != 0) {
        qa_buf_free(&cmd);
        return -1;
    }
#if defined(_WIN32)
    if (qa_buf_append_cstr(&cmd, "\"") != 0) {
        qa_buf_free(&cmd);
        return -1;
    }
#endif
    if (cmd.oom) {
        qa_buf_free(&cmd);
        return -1;
    }
    raw = system(cmd.data);
    qa_buf_free(&cmd);

    if (qa_read_file(out_path, &res->out, &res->out_len) != 0) {
        res->out = NULL;
        res->out_len = 0u;
    }
    if (qa_read_file(err_path, &res->err, &res->err_len) != 0) {
        res->err = NULL;
        res->err_len = 0u;
    }
    (void)remove(out_path);
    (void)remove(err_path);

#if defined(_WIN32)
    res->exit_code = raw;
#else
    if (raw == -1) {
        res->exit_code = -1;
    } else if (WIFEXITED(raw)) {
        res->exit_code = WEXITSTATUS(raw);
    } else {
        res->exit_code = -1;
    }
#endif
    if (ctx != NULL) {
        ++ctx->checks;
        if (res->exit_code < 0) {
            ++ctx->failures;
            (void)printf("FAIL [%s] process spawn failed: %s\n", ctx->name != NULL ? ctx->name : "qa", argv[0]);
        }
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Text / UTF-8 / HTML helpers                                               */
/* ------------------------------------------------------------------------- */

int qa_utf8_valid(const unsigned char *data, size_t len)
{
    size_t i = 0u;

    while (i < len) {
        unsigned char c = data[i];
        if (c < 0x80u) {
            ++i;
            continue;
        }
        if (c >= 0xC2u && c <= 0xDFu) {
            if (i + 1u >= len || (data[i + 1u] & 0xC0u) != 0x80u) {
                return 0;
            }
            i += 2u;
        } else if (c >= 0xE0u && c <= 0xEFu) {
            unsigned char c1;
            unsigned char c2;
            if (i + 2u >= len) {
                return 0;
            }
            c1 = data[i + 1u];
            c2 = data[i + 2u];
            if ((c1 & 0xC0u) != 0x80u || (c2 & 0xC0u) != 0x80u) {
                return 0;
            }
            if (c == 0xE0u && c1 < 0xA0u) {
                return 0;
            }
            if (c == 0xEDu && c1 >= 0xA0u) {
                return 0;
            }
            i += 3u;
        } else if (c >= 0xF0u && c <= 0xF4u) {
            unsigned char c1;
            unsigned char c2;
            unsigned char c3;
            if (i + 3u >= len) {
                return 0;
            }
            c1 = data[i + 1u];
            c2 = data[i + 2u];
            c3 = data[i + 3u];
            if ((c1 & 0xC0u) != 0x80u || (c2 & 0xC0u) != 0x80u || (c3 & 0xC0u) != 0x80u) {
                return 0;
            }
            if (c == 0xF0u && c1 < 0x90u) {
                return 0;
            }
            if (c == 0xF4u && c1 > 0x8Fu) {
                return 0;
            }
            i += 4u;
        } else {
            return 0;
        }
    }
    return 1;
}

int qa_contains_byte(const char *data, size_t len, unsigned char byte)
{
    size_t i;

    if (data == NULL) {
        return 0;
    }
    for (i = 0u; i < len; ++i) {
        if ((unsigned char)data[i] == byte) {
            return 1;
        }
    }
    return 0;
}

int qa_text_has_control(const char *data, size_t len)
{
    size_t i;

    if (data == NULL) {
        return 1;
    }
    for (i = 0u; i < len; ++i) {
        unsigned char c = (unsigned char)data[i];
        if ((c < 0x20u && c != '\n' && c != '\r' && c != '\t') || c == 0x7Fu) {
            return 1;
        }
    }
    return 0;
}

size_t qa_count_substr(const char *haystack, const char *needle)
{
    size_t count = 0u;
    size_t nlen;
    const char *p = haystack;

    if (haystack == NULL || needle == NULL) {
        return 0u;
    }
    nlen = strlen(needle);
    if (nlen == 0u) {
        return 0u;
    }
    while ((p = strstr(p, needle)) != NULL) {
        ++count;
        p += nlen;
    }
    return count;
}

void qa_html_escape(const char *src, qa_buf *out)
{
    const unsigned char *p;

    if (out == NULL) {
        return;
    }
    if (src == NULL) {
        return;
    }
    for (p = (const unsigned char *)src; *p != '\0'; ++p) {
        unsigned char c = *p;
        if (c < 0x20u || c == 0x7Fu) {
            (void)qa_buf_append(out, " ", 1u);
        } else if (c == '&') {
            (void)qa_buf_append(out, "&amp;", 5u);
        } else if (c == '<') {
            (void)qa_buf_append(out, "&lt;", 4u);
        } else if (c == '>') {
            (void)qa_buf_append(out, "&gt;", 4u);
        } else if (c == '"') {
            (void)qa_buf_append(out, "&quot;", 6u);
        } else if (c == '\'') {
            (void)qa_buf_append(out, "&#39;", 5u);
        } else {
            (void)qa_buf_append(out, (const char *)p, 1u);
        }
    }
}

int qa_html_unescape(const char *src, size_t len, qa_buf *out)
{
    size_t i = 0u;

    if (out == NULL) {
        return -1;
    }
    if (src == NULL) {
        return 0;
    }
    while (i < len) {
        if (src[i] == '&') {
            if (len - i >= 5u && memcmp(src + i, "&amp;", 5u) == 0) {
                if (qa_buf_append(out, "&", 1u) != 0) { return -1; }
                i += 5u;
                continue;
            }
            if (len - i >= 4u && memcmp(src + i, "&lt;", 4u) == 0) {
                if (qa_buf_append(out, "<", 1u) != 0) { return -1; }
                i += 4u;
                continue;
            }
            if (len - i >= 4u && memcmp(src + i, "&gt;", 4u) == 0) {
                if (qa_buf_append(out, ">", 1u) != 0) { return -1; }
                i += 4u;
                continue;
            }
            if (len - i >= 6u && memcmp(src + i, "&quot;", 6u) == 0) {
                if (qa_buf_append(out, "\"", 1u) != 0) { return -1; }
                i += 6u;
                continue;
            }
            if (len - i >= 5u && memcmp(src + i, "&#39;", 5u) == 0) {
                if (qa_buf_append(out, "'", 1u) != 0) { return -1; }
                i += 5u;
                continue;
            }
            if (len - i >= 6u && memcmp(src + i, "&#x27;", 6u) == 0) {
                if (qa_buf_append(out, "'", 1u) != 0) { return -1; }
                i += 6u;
                continue;
            }
        }
        if (qa_buf_append(out, src + i, 1u) != 0) {
            return -1;
        }
        ++i;
    }
    return 0;
}

int qa_html_strip_tags(const char *html, size_t len, qa_buf *out)
{
    qa_buf text;
    size_t i = 0u;
    int rc;

    if (out == NULL || html == NULL) {
        return -1;
    }
    qa_buf_init(&text);
    while (i < len) {
        if (html[i] == '<') {
            size_t j = i + 1u;
            while (j < len && html[j] != '>') {
                ++j;
            }
            if (j < len) {
                i = j + 1u;
                continue;
            }
        }
        if (qa_buf_append(&text, html + i, 1u) != 0) {
            qa_buf_free(&text);
            return -1;
        }
        ++i;
    }
    rc = qa_html_unescape(text.data != NULL ? text.data : "", text.len, out);
    qa_buf_free(&text);
    return rc;
}

void qa_trim_inplace(char *text)
{
    size_t len;
    size_t start = 0u;

    if (text == NULL) {
        return;
    }
    len = strlen(text);
    while (start < len && (text[start] == ' ' || text[start] == '\t' || text[start] == '\r' || text[start] == '\n')) {
        ++start;
    }
    while (len > start && (text[len - 1u] == ' ' || text[len - 1u] == '\t' || text[len - 1u] == '\r' ||
                           text[len - 1u] == '\n')) {
        --len;
    }
    if (start > 0u && len >= start) {
        memmove(text, text + start, len - start);
    }
    text[len - start] = '\0';
}

int qa_html_extract_between(const char *html, size_t len, const char *start, const char *end, size_t from,
                            qa_buf *out, size_t *out_start)
{
    size_t slen;
    size_t elen;
    size_t pos = from;
    size_t begin;
    size_t finish;

    if (html == NULL || start == NULL || end == NULL || out == NULL || from > len) {
        return -1;
    }
    slen = strlen(start);
    elen = strlen(end);
    while (pos + slen <= len) {
        if (memcmp(html + pos, start, slen) == 0) {
            begin = pos + slen;
            finish = begin;
            while (finish + elen <= len) {
                if (memcmp(html + finish, end, elen) == 0) {
                    if (out_start != NULL) {
                        *out_start = pos;
                    }
                    return qa_buf_append(out, html + begin, finish - begin);
                }
                ++finish;
            }
            return -1;
        }
        ++pos;
    }
    return -1;
}

int qa_html_has(const char *html, const char *needle)
{
    return html != NULL && needle != NULL && strstr(html, needle) != NULL;
}

const char *qa_strstr(const char *haystack, const char *needle)
{
    if (haystack == NULL || needle == NULL) {
        return NULL;
    }
    return strstr(haystack, needle);
}

/* ------------------------------------------------------------------------- */
/* Embedded image data URI validation                                        */
/* ------------------------------------------------------------------------- */

static int qa_b64_value(int c)
{
    if (c >= 'A' && c <= 'Z') {
        return c - 'A';
    }
    if (c >= 'a' && c <= 'z') {
        return c - 'a' + 26;
    }
    if (c >= '0' && c <= '9') {
        return c - '0' + 52;
    }
    if (c == '+') {
        return 62;
    }
    if (c == '/') {
        return 63;
    }
    return -1;
}

static int qa_b64_decode_prefix(const char *payload, size_t len, unsigned char *out, size_t out_cap, size_t *out_len)
{
    size_t i = 0u;
    size_t used = 0u;

    while (i + 4u <= len && used + 3u <= out_cap) {
        int v0;
        int v1;
        int v2;
        int v3;
        if (payload[i] == '=' || payload[i + 1u] == '=') {
            break;
        }
        v0 = qa_b64_value((unsigned char)payload[i]);
        v1 = qa_b64_value((unsigned char)payload[i + 1u]);
        v2 = payload[i + 2u] == '=' ? 0 : qa_b64_value((unsigned char)payload[i + 2u]);
        v3 = payload[i + 3u] == '=' ? 0 : qa_b64_value((unsigned char)payload[i + 3u]);
        if (v0 < 0 || v1 < 0 || v2 < 0 || v3 < 0) {
            return -1;
        }
        out[used++] = (unsigned char)((v0 << 2) | (v1 >> 4));
        if (payload[i + 2u] != '=' && used < out_cap) {
            out[used++] = (unsigned char)(((v1 & 0x0F) << 4) | (v2 >> 2));
        }
        if (payload[i + 3u] != '=' && used < out_cap) {
            out[used++] = (unsigned char)(((v2 & 0x03) << 6) | v3);
        }
        i += 4u;
        if (payload[i - 1u] == '=') {
            break;
        }
    }
    *out_len = used;
    return i > 0u ? 0 : -1;
}

static unsigned int qa_read_be32(const unsigned char *p)
{
    return ((unsigned int)p[0] << 24) | ((unsigned int)p[1] << 16) | ((unsigned int)p[2] << 8) | (unsigned int)p[3];
}

static unsigned int qa_read_le16(const unsigned char *p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8);
}

static unsigned int qa_read_le32(const unsigned char *p)
{
    return (unsigned int)p[0] | ((unsigned int)p[1] << 8) | ((unsigned int)p[2] << 16) | ((unsigned int)p[3] << 24);
}

int qa_validate_data_uri(const char *uri, size_t len, qa_image_info *info)
{
    static const char *const prefixes[] = {
        "data:image/png;base64,",
        "data:image/bmp;base64,",
        "data:image/jpeg;base64,",
        "data:image/gif;base64,",
        "data:image/webp;base64,"
    };
    const char *payload;
    size_t payload_len;
    size_t i;
    size_t prefix_index = 0u;
    int padding_started = 0;
    unsigned char head[256];
    size_t head_len = 0u;

    if (info == NULL) {
        return 0;
    }
    memset(info, 0, sizeof(*info));
    if (uri == NULL || len == 0u) {
        return 0;
    }
    for (i = 0u; i < sizeof(prefixes) / sizeof(prefixes[0]); ++i) {
        size_t plen = strlen(prefixes[i]);
        if (len > plen && memcmp(uri, prefixes[i], plen) == 0) {
            prefix_index = i;
            break;
        }
    }
    if (i == sizeof(prefixes) / sizeof(prefixes[0])) {
        return 0;
    }
    payload = uri + strlen(prefixes[prefix_index]);
    payload_len = len - strlen(prefixes[prefix_index]);
    if (payload_len == 0u || (payload_len % 4u) != 0u) {
        return 0;
    }
    for (i = 0u; i < payload_len; ++i) {
        char c = payload[i];
        if (c == '=') {
            if (i + 2u < payload_len) {
                return 0;
            }
            padding_started = 1;
            continue;
        }
        if (padding_started) {
            return 0;
        }
        if (qa_b64_value((unsigned char)c) < 0) {
            return 0;
        }
    }
    if (padding_started && payload_len >= 2u && payload[payload_len - 2u] == '=' && payload[payload_len - 1u] != '=') {
        return 0;
    }
    if (qa_b64_decode_prefix(payload, payload_len, head, sizeof(head), &head_len) != 0) {
        return 0;
    }
    if (prefix_index == 0u) {
        static const unsigned char sig[8] = {0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au};
        if (head_len < 24u || memcmp(head, sig, 8u) != 0 || memcmp(head + 12u, "IHDR", 4u) != 0) {
            return 0;
        }
        info->ok = 1;
        (void)snprintf(info->mime, sizeof(info->mime), "png");
        info->width = qa_read_be32(head + 16u);
        info->height = qa_read_be32(head + 20u);
    } else if (prefix_index == 1u) {
        if (head_len < 30u || head[0] != 'B' || head[1] != 'M') {
            return 0;
        }
        {
            unsigned int dib = qa_read_le32(head + 14u);
            int32_t w;
            int32_t h;
            uint32_t uw;
            uint32_t uh;
            if (dib < 40u || head_len < 26u) {
                return 0;
            }
            w = (int32_t)qa_read_le32(head + 18u);
            h = (int32_t)qa_read_le32(head + 22u);
            if (w <= 0 || h == 0) {
                return 0;
            }
            uw = (uint32_t)w;
            uh = h < 0 ? (uint32_t)(-(int64_t)h) : (uint32_t)h;
            info->ok = 1;
            (void)snprintf(info->mime, sizeof(info->mime), "bmp");
            info->width = (unsigned int)uw;
            info->height = (unsigned int)uh;
        }
    } else if (prefix_index == 3u) {
        if (head_len < 10u ||
            !(memcmp(head, "GIF87a", 6u) == 0 || memcmp(head, "GIF89a", 6u) == 0)) {
            return 0;
        }
        info->ok = 1;
        (void)snprintf(info->mime, sizeof(info->mime), "gif");
        info->width = qa_read_le16(head + 6u);
        info->height = qa_read_le16(head + 8u);
    } else {
        return 0;
    }
    if (info->width == 0u || info->height == 0u) {
        info->ok = 0;
        return 0;
    }
    return 1;
}
