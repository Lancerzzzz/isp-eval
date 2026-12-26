#ifndef QA_HTML_UTIL_H
#define QA_HTML_UTIL_H

#include <stddef.h>
#include <stdio.h>

#define QA_HTML_PATH_MAX 2048u
#define QA_HTML_MSG_MAX 512u
#define QA_SKIP_RETURN_CODE 77

typedef struct qa_ctx {
    const char *name;
    int checks;
    int failures;
} qa_ctx;

void qa_ctx_init(qa_ctx *ctx, const char *name);
void qa_check_impl(qa_ctx *ctx, int cond, const char *file, int line, const char *fmt, ...);
int qa_ctx_finish(const qa_ctx *ctx);

#define QA_CHECK(ctx, cond, ...) qa_check_impl((ctx), (cond) ? 1 : 0, __FILE__, __LINE__, __VA_ARGS__)
#define QA_CHECK_EQ_STR(ctx, actual, expected, label) \
    qa_check_impl((ctx), (actual) != NULL && (expected) != NULL && strcmp((actual), (expected)) == 0, __FILE__, \
                  __LINE__, "%s: expected [%s] got [%s]", (label), (expected) != NULL ? (expected) : "(null)", \
                  (actual) != NULL ? (actual) : "(null)")

typedef struct qa_buf {
    char *data;
    size_t len;
    size_t cap;
    int oom;
} qa_buf;

void qa_buf_init(qa_buf *buf);
void qa_buf_free(qa_buf *buf);
int qa_buf_append(qa_buf *buf, const char *data, size_t len);
int qa_buf_append_cstr(qa_buf *buf, const char *text);
int qa_buf_appendf(qa_buf *buf, const char *fmt, ...);
int qa_buf_printf(qa_buf *buf, const char *fmt, ...);
char *qa_buf_detach(qa_buf *buf);

typedef struct qa_strlist {
    char **items;
    size_t count;
    size_t cap;
} qa_strlist;

void qa_strlist_free(qa_strlist *list);
int qa_list_dir(const char *path, qa_strlist *out, int want_dirs, int want_files);

int qa_path_join(char *out, size_t out_cap, const char *a, const char *b);
int qa_path_is_file(const char *path);
int qa_path_is_dir(const char *path);
int qa_make_absolute(const char *path, char *out, size_t out_cap);
int qa_mkdir_p(const char *path);
int qa_remove_tree(const char *path);
int qa_copy_file(const char *src, const char *dst);
int qa_copy_tree(const char *src, const char *dst);
int qa_read_file(const char *path, char **data, size_t *size);
int qa_write_file(const char *path, const void *data, size_t size);
int qa_file_size(const char *path, size_t *size);
int qa_files_equal(const char *a, const char *b);

typedef struct qa_proc_result {
    int exit_code;
    char *out;
    size_t out_len;
    char *err;
    size_t err_len;
} qa_proc_result;

void qa_proc_result_free(qa_proc_result *res);
/*
 * Run a real process via the C runtime shell with stdout/stderr redirected to
 * private capture files under workdir.  argv[0] is the executable.
 */
int qa_run_process(qa_ctx *ctx, const char *const *argv, size_t argc, const char *workdir, const char *tag,
                   qa_proc_result *res);

int qa_utf8_valid(const unsigned char *data, size_t len);
int qa_contains_byte(const char *data, size_t len, unsigned char byte);
int qa_text_has_control(const char *data, size_t len);
size_t qa_count_substr(const char *haystack, const char *needle);

void qa_html_escape(const char *src, qa_buf *out);
int qa_html_unescape(const char *src, size_t len, qa_buf *out);
int qa_html_strip_tags(const char *html, size_t len, qa_buf *out);
void qa_trim_inplace(char *text);
int qa_html_extract_between(const char *html, size_t len, const char *start, const char *end, size_t from,
                            qa_buf *out, size_t *out_start);
int qa_html_has(const char *html, const char *needle);
const char *qa_strstr(const char *haystack, const char *needle);

typedef struct qa_image_info {
    int ok;
    char mime[32];
    unsigned int width;
    unsigned int height;
} qa_image_info;

int qa_validate_data_uri(const char *uri, size_t len, qa_image_info *info);

#endif /* QA_HTML_UTIL_H */
