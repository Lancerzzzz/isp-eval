#ifndef ISP_EVAL_TRACE_IO_TEST_UTIL_H
#define ISP_EVAL_TRACE_IO_TEST_UTIL_H

#include <stdbool.h>
#include <stddef.h>

void test_join_path(char *out, size_t cap, const char *base, const char *rel);
int test_write_bytes(const char *path, const void *data, size_t len);
int test_write_text(const char *path, const char *text);
long test_read_file(const char *path, char *out, size_t cap);
bool test_file_exists(const char *path);
bool test_dir_exists(const char *path);
int test_make_dir(const char *path);
int test_remove_file(const char *path);
int test_remove_dir(const char *path);
int test_reset_dir(const char *path);
bool test_getcwd(char *out, size_t cap);
bool test_chdir(const char *path);
bool test_replace_inplace(char *buf, size_t cap, const char *find, const char *repl);
bool test_append(char *buf, size_t cap, const char *text);
const char *test_tmp_base(void);
char *test_topic_dir(const char *topic);

#endif /* ISP_EVAL_TRACE_IO_TEST_UTIL_H */
