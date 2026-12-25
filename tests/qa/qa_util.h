#ifndef ISP_EVAL_QA_UTIL_H
#define ISP_EVAL_QA_UTIL_H

#include "isp_eval/isp_eval.h"
#include <stddef.h>
#include <stdint.h>

#define QA_SKIP_RETURN_CODE 77

typedef struct qa_ctx {
    const char *mode;
    int checks;
    int failures;
} qa_ctx;

void qa_ctx_init(qa_ctx *ctx, const char *mode);
void qa_check_impl(qa_ctx *ctx, int cond, const char *file, int line, const char *fmt, ...);
#define QA_CHECK(ctx, cond, ...) qa_check_impl((ctx), (cond), __FILE__, __LINE__, __VA_ARGS__)
int qa_ctx_finish(const qa_ctx *ctx);

/* Strings */
int qa_str_contains(const char *haystack, const char *needle);
int qa_str_starts_with(const char *s, const char *prefix);
int qa_str_ends_with(const char *s, const char *suffix);

/* Filesystem */
int qa_path_join(char *out, size_t out_size, const char *a, const char *b);
int qa_make_absolute(const char *path, char *out, size_t out_size);
int qa_read_file(const char *path, unsigned char **out, size_t *out_size, char *err, size_t err_size);
int qa_write_file(const char *path, const void *data, size_t size, char *err, size_t err_size);
int qa_file_exists(const char *path);
int qa_dir_exists(const char *path);
int qa_file_size(const char *path, uint64_t *out_size);
int qa_copy_file(const char *src, const char *dst, char *err, size_t err_size);
int qa_ensure_dir(const char *path, char *err, size_t err_size);
int qa_copy_dir(const char *src, const char *dst, char *err, size_t err_size);
int qa_chdir(const char *path, char *err, size_t err_size);
int qa_getcwd(char *out, size_t out_size);

/* Child processes */
int qa_spawn(const char *exe, const char *const args[], char *err, size_t err_size);
int qa_run_generator(const char *synth_exe, const char *out_dir, char *err, size_t err_size);

/* PPM P6 strict helpers */
int qa_ppm_build(uint32_t width, uint32_t height, const unsigned char *rgb, unsigned char **out,
                 size_t *out_size, char *err, size_t err_size);
int qa_ppm_parse_strict(const unsigned char *data, size_t size, uint32_t *out_width, uint32_t *out_height,
                        const unsigned char **out_raster, size_t *out_raster_size, char *err, size_t err_size);

/* Source reading into QA-owned frame copies */
typedef struct qa_image {
    isp_eval_pixel_format format;
    uint32_t width;
    uint32_t height;
    uint32_t stride_y; /* packed valid data: width for NV12, width*3 for RGB */
    uint32_t stride_uv;
    isp_eval_yuv_range range;
    isp_eval_yuv_matrix matrix;
    unsigned char *data;
    size_t data_size;
} qa_image;

typedef struct qa_images {
    size_t count;
    qa_image *frames;
} qa_images;

int qa_source_read_all(const isp_eval_source_spec *spec, isp_eval_source_info *info_out, qa_images *out,
                       char *err, size_t err_size);
void qa_images_free(qa_images *images);
uint8_t qa_img_y(const qa_image *img, uint32_t x, uint32_t y);
uint8_t qa_img_u(const qa_image *img, uint32_t x, uint32_t y);
uint8_t qa_img_v(const qa_image *img, uint32_t x, uint32_t y);
const unsigned char *qa_img_rgb(const qa_image *img, uint32_t x, uint32_t y);

#endif /* ISP_EVAL_QA_UTIL_H */
