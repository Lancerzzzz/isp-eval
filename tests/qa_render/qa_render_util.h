#ifndef QA_RENDER_UTIL_H
#define QA_RENDER_UTIL_H

#include "isp_eval/isp_eval.h"

#include <stddef.h>
#include <stdint.h>

#define QR_PATH_MAX 2048
#define QR_MANIFEST_MAX 128

int qr_path_is_absolute(const char *path);
int qr_relative_path_is_safe(const char *path);
int qr_dirname(const char *path, char *out, size_t out_size);
int qr_remove_tree(const char *path);
int qr_fresh_dir(const char *path, char *err, size_t err_size);
int qr_ensure_parent_dir(const char *file_path, char *err, size_t err_size);
int qr_delete_file(const char *path, char *err, size_t err_size);
int qr_read_text_file(const char *path, char **out, size_t *out_size, char *err, size_t err_size);
int qr_write_text(const char *path, const char *text, char *err, size_t err_size);
int qr_write_ppm(const char *path, uint32_t width, uint32_t height, const unsigned char *rgb, char *err,
                 size_t err_size);
int qr_truncate_one_byte(const char *path, char *err, size_t err_size);

int qr_find_manifests(const char *root, char paths[][QR_PATH_MAX], size_t max_paths, size_t *out_count,
                      char *err, size_t err_size);
int qr_raw_manifest_value(const char *text, const char *section, const char *key, char *out, size_t out_size);
int qr_manifest_edit_value(const char *src, const char *section, const char *key, const char *new_value,
                           char **out);
int qr_manifest_remove_section(const char *src, const char *section, char **out);
int qr_manifest_replace_with_invalid_ref(const char *src, const char *kind_name, char **out);
int qr_manifest_append_section(const char *src, const char *section_text, char **out);
int qr_manifest_has_section(const char *src, const char *section);
int qr_manifest_has_expected_verdict_comment(const char *text, char *out, size_t out_size);

#endif /* QA_RENDER_UTIL_H */
