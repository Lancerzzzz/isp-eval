#ifndef QA_DETAIL_UTIL_H
#define QA_DETAIL_UTIL_H

#include "isp_eval/isp_eval.h"

#include <stddef.h>

#define QD_PATH_MAX 2048
#define QD_MANIFEST_MAX 64

int qd_path_is_absolute(const char *path);
int qd_dirname(const char *path, char *out, size_t out_size);
int qd_remove_tree(const char *path);
int qd_fresh_dir(const char *path, char *err, size_t err_size);
int qd_ensure_parent_dir(const char *file_path, char *err, size_t err_size);

/* Recursively finds files named manifest.ini under root (sorted, depth <= 8). */
int qd_find_manifests(const char *root, char paths[][QD_PATH_MAX], size_t max_paths, size_t *out_count,
                      char *err, size_t err_size);

/* Raw manifest text lookup (ignores comments/blank lines, trims key/value). */
int qd_raw_manifest_value(const char *text, const char *section, const char *key, char *out, size_t out_size);

/* Text transformations used to construct negative fixtures on copied samples. */
int qd_manifest_edit_value(const char *src, const char *section, const char *key, const char *new_value,
                           char **out);
int qd_manifest_remove_guard_sections(const char *src, const isp_eval_manifest *manifest, char **out,
                                      size_t *removed_out);
int qd_manifest_toggle_arm_b_matrix(const char *src, char **out);

int qd_write_text(const char *path, const char *text, char *err, size_t err_size);

#endif /* QA_DETAIL_UTIL_H */
