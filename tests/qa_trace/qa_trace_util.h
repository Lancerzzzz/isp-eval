#ifndef QA_TRACE_UTIL_H
#define QA_TRACE_UTIL_H

#include <stddef.h>
#include <stdint.h>

#define QT_PATH_MAX 2048
#define QT_CSV_MAX_FIELDS 64
#define QT_CSV_FIELD_MAX 1024
#define QT_INI_NAME_MAX 64

typedef struct qt_buf {
    char *data;
    size_t len;
    size_t cap;
} qt_buf;

typedef struct qt_lines {
    char **items;
    size_t count;
    size_t cap;
} qt_lines;

typedef struct qt_csv_fields {
    size_t count;
    char fields[QT_CSV_MAX_FIELDS][QT_CSV_FIELD_MAX];
} qt_csv_fields;

/* Buffers/lines */
void qt_buf_init(qt_buf *buf);
void qt_buf_free(qt_buf *buf);
int qt_buf_append(qt_buf *buf, const char *text);
int qt_buf_append_n(qt_buf *buf, const char *text, size_t len);
int qt_buf_append_char(qt_buf *buf, char c);
int qt_buf_appendf(qt_buf *buf, const char *fmt, ...);

void qt_lines_init(qt_lines *lines);
void qt_lines_free(qt_lines *lines);
int qt_lines_from_text(const char *text, qt_lines *out);
int qt_lines_to_text(const qt_lines *lines, qt_buf *out);
int qt_lines_set(qt_lines *lines, size_t index, const char *text);
int qt_lines_insert(qt_lines *lines, size_t index, const char *text);
int qt_lines_remove(qt_lines *lines, size_t index);

/* Strings */
char *qt_strdup(const char *s);
void qt_trim(char *s);
int qt_str_contains(const char *haystack, const char *needle);
int qt_parse_double_strict(const char *text, double *out);
int qt_parse_u64_strict(const char *text, uint64_t *out);
int qt_double_is_finite(double value);
double qt_abs_d(double value);

/* Paths/files */
int qt_path_is_absolute(const char *path);
int qt_path_is_safe_relative(const char *path);
const char *qt_basename(const char *path);
int qt_dirname(const char *path, char *out, size_t out_size);
int qt_path_join(char *out, size_t out_size, const char *a, const char *b);
int qt_make_absolute(const char *path, char *out, size_t out_size);
int qt_getcwd(char *out, size_t out_size);
int qt_file_exists(const char *path);
int qt_dir_exists(const char *path);
int qt_ensure_dir(const char *path, char *err, size_t err_size);
int qt_remove_file(const char *path, char *err, size_t err_size);
int qt_remove_tree(const char *path, char *err, size_t err_size);
int qt_fresh_dir(const char *path, char *err, size_t err_size);
int qt_read_text(const char *path, char **out, size_t *out_len, char *err, size_t err_size);
int qt_write_text(const char *path, const char *text, char *err, size_t err_size);
int qt_copy_file(const char *src, const char *dst, char *err, size_t err_size);
int qt_copy_dir(const char *src, const char *dst, char *err, size_t err_size);
int qt_ensure_parent_dir(const char *file_path, char *err, size_t err_size);

/* Directory discovery (recursive, deterministic order) */
int qt_find_manifests(const char *root, char paths[][QT_PATH_MAX], size_t max_paths, size_t *out_count,
                      char *err, size_t err_size);
int qt_find_dir_by_name(const char *root, const char *name, char *out, size_t out_size, char *err,
                        size_t err_size);

/* Process execution (wait for exit, return exit code or -1 on spawn error) */
int qt_spawn(const char *exe, const char *const args[], char *err, size_t err_size);
int qt_run_generator(const char *exe, const char *out_dir, char *err, size_t err_size);
int qt_run_trace_cli(const char *cli, const char *manifest, const char *out_dir, char *err, size_t err_size);

/* INI text helpers (line based, preserves comments when rewriting) */
int qt_ini_get_value(const char *text, const char *section, const char *key, char *out, size_t out_size);
int qt_ini_section_names(const char *text, char names[][QT_INI_NAME_MAX], size_t max_names, size_t *out_count);
int qt_ini_set_value(qt_lines *lines, const char *section, const char *key, const char *value);
int qt_ini_remove_section(qt_lines *lines, const char *section);
int qt_ini_remove_sections_prefix(qt_lines *lines, const char *prefix);

/* CSV line helpers (RFC4180 field escaping on write) */
int qt_csv_parse_line(const char *line, qt_csv_fields *out);
int qt_csv_format_line(const qt_csv_fields *in, qt_buf *out);
int qt_csv_col_index(const qt_csv_fields *header, const char *name);

#endif /* QA_TRACE_UTIL_H */
