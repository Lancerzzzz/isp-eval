#ifndef QA_OPTICS_UTIL_H
#define QA_OPTICS_UTIL_H

#include "isp_eval/isp_eval.h"

#include <stddef.h>

#define QO_PATH_MAX 2048
#define QO_MANIFEST_MAX 64

int qo_path_is_absolute(const char *path);
int qo_dirname(const char *path, char *out, size_t out_size);
int qo_remove_tree(const char *path);
int qo_fresh_dir(const char *path, char *err, size_t err_size);
int qo_ensure_parent_dir(const char *file_path, char *err, size_t err_size);
int qo_delete_file(const char *path, char *err, size_t err_size);

int qo_find_manifests(const char *root, char paths[][QO_PATH_MAX], size_t max_paths, size_t *out_count,
                      char *err, size_t err_size);
int qo_raw_manifest_value(const char *text, const char *section, const char *key, char *out, size_t out_size);
int qo_manifest_edit_value(const char *src, const char *section, const char *key, const char *new_value,
                           char **out);
int qo_manifest_remove_sections_by_role(const char *src, const isp_eval_manifest *manifest,
                                        isp_eval_roi_role role, char **out, size_t *removed_out);
int qo_manifest_remove_section(const char *src, const char *section, char **out);
int qo_manifest_toggle_arm_b_matrix(const char *src, char **out);
int qo_write_text(const char *path, const char *text, char *err, size_t err_size);

#endif /* QA_OPTICS_UTIL_H */
