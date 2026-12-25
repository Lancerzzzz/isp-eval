#include "qa_util.h"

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
#define QA_MKDIR_ONE(path) _mkdir(path)
#define QA_CHDIR(path) _chdir(path)
#define QA_GETCWD(buf, size) _getcwd((buf), (int)(size))
#else
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#define QA_MKDIR_ONE(path) mkdir((path), 0755)
#define QA_CHDIR(path) chdir(path)
#define QA_GETCWD(buf, size) getcwd((buf), (size))
#endif

void qa_ctx_init(qa_ctx *ctx, const char *mode)
{
    ctx->mode = mode;
    ctx->checks = 0;
    ctx->failures = 0;
}

void qa_check_impl(qa_ctx *ctx, int cond, const char *file, int line, const char *fmt, ...)
{
    va_list args;
    ++ctx->checks;
    if (cond) {
        return;
    }
    ++ctx->failures;
    (void)printf("FAIL [%s] ", ctx->mode != NULL ? ctx->mode : "qa");
    va_start(args, fmt);
    (void)vprintf(fmt, args);
    va_end(args);
    (void)printf(" (%s:%d)\n", file, line);
    (void)fflush(stdout);
}

int qa_ctx_finish(const qa_ctx *ctx)
{
    (void)printf("qa %s: %d checks, %d failures\n", ctx->mode != NULL ? ctx->mode : "qa", ctx->checks,
                 ctx->failures);
    return ctx->failures == 0 ? 0 : 1;
}

int qa_str_contains(const char *haystack, const char *needle)
{
    return haystack != NULL && needle != NULL && strstr(haystack, needle) != NULL;
}

int qa_str_starts_with(const char *s, const char *prefix)
{
    size_t n;
    if (s == NULL || prefix == NULL) {
        return 0;
    }
    n = strlen(prefix);
    return strncmp(s, prefix, n) == 0;
}

int qa_str_ends_with(const char *s, const char *suffix)
{
    size_t ls, lf;
    if (s == NULL || suffix == NULL) {
        return 0;
    }
    ls = strlen(s);
    lf = strlen(suffix);
    return ls >= lf && strcmp(s + ls - lf, suffix) == 0;
}

int qa_path_join(char *out, size_t out_size, const char *a, const char *b)
{
    int n;
    if (out == NULL || out_size == 0 || a == NULL || b == NULL) {
        return -1;
    }
    if (a[0] == '\0') {
        n = snprintf(out, out_size, "%s", b);
    } else if (b[0] == '\0') {
        n = snprintf(out, out_size, "%s", a);
    } else if (strchr(a, '/') != NULL && strchr(a, '\\') == NULL) {
        size_t la = strlen(a);
        int need_sep = !(la > 0 && a[la - 1] == '/');
        n = snprintf(out, out_size, "%s%s%s", a, need_sep ? "/" : "", b);
    } else {
        size_t la = strlen(a);
        int need_sep = !(la > 0 && (a[la - 1] == '/' || a[la - 1] == '\\'));
        n = snprintf(out, out_size, "%s%s%s", a, need_sep ? "/" : "", b);
    }
    if (n < 0 || (size_t)n >= out_size) {
        return -1;
    }
    return 0;
}

int qa_make_absolute(const char *path, char *out, size_t out_size)
{
    char cwd[1024];
    if (path == NULL || out == NULL || out_size == 0 || path[0] == '\0') {
        return -1;
    }
    if (((path[0] >= 'A' && path[0] <= 'Z') || (path[0] >= 'a' && path[0] <= 'z')) && path[1] == ':') {
        if (strlen(path) >= out_size) {
            return -1;
        }
        memcpy(out, path, strlen(path) + 1u);
        return 0;
    }
    if (path[0] == '/' || path[0] == '\\') {
        if (strlen(path) >= out_size) {
            return -1;
        }
        memcpy(out, path, strlen(path) + 1u);
        return 0;
    }
    if (qa_getcwd(cwd, sizeof(cwd)) != 0) {
        return -1;
    }
    return qa_path_join(out, out_size, cwd, path);
}

int qa_read_file(const char *path, unsigned char **out, size_t *out_size, char *err, size_t err_size)
{
    FILE *file;
    long len;
    size_t got;
    unsigned char *buf;

    if (out != NULL) {
        *out = NULL;
    }
    if (out_size != NULL) {
        *out_size = 0;
    }
    file = fopen(path, "rb");
    if (file == NULL) {
        if (err && err_size) {
            (void)snprintf(err, err_size, "cannot open '%s' for reading", path);
        }
        return -1;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        (void)fclose(file);
        if (err && err_size) {
            (void)snprintf(err, err_size, "cannot seek '%s'", path);
        }
        return -1;
    }
    len = ftell(file);
    if (len < 0) {
        (void)fclose(file);
        if (err && err_size) {
            (void)snprintf(err, err_size, "cannot size '%s'", path);
        }
        return -1;
    }
    if (fseek(file, 0, SEEK_SET) != 0) {
        (void)fclose(file);
        if (err && err_size) {
            (void)snprintf(err, err_size, "cannot rewind '%s'", path);
        }
        return -1;
    }
    buf = (unsigned char *)malloc((size_t)len + 1u);
    if (buf == NULL) {
        (void)fclose(file);
        if (err && err_size) {
            (void)snprintf(err, err_size, "out of memory reading '%s'", path);
        }
        return -1;
    }
    got = fread(buf, 1, (size_t)len, file);
    (void)fclose(file);
    if (got != (size_t)len) {
        free(buf);
        if (err && err_size) {
            (void)snprintf(err, err_size, "short read on '%s'", path);
        }
        return -1;
    }
    buf[got] = '\0';
    if (out != NULL) {
        *out = buf;
    } else {
        free(buf);
    }
    if (out_size != NULL) {
        *out_size = got;
    }
    return 0;
}

int qa_write_file(const char *path, const void *data, size_t size, char *err, size_t err_size)
{
    FILE *file = fopen(path, "wb");
    size_t wrote;
    if (file == NULL) {
        if (err && err_size) {
            (void)snprintf(err, err_size, "cannot open '%s' for writing", path);
        }
        return -1;
    }
    wrote = size > 0 ? fwrite(data, 1, size, file) : 0;
    if (wrote != size || fclose(file) != 0) {
        if (err && err_size) {
            (void)snprintf(err, err_size, "cannot write '%s'", path);
        }
        return -1;
    }
    return 0;
}

int qa_file_exists(const char *path)
{
    struct stat st;
    return path != NULL && stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

int qa_dir_exists(const char *path)
{
    struct stat st;
    return path != NULL && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

int qa_file_size(const char *path, uint64_t *out_size)
{
    struct stat st;
    if (path == NULL || stat(path, &st) != 0 || !S_ISREG(st.st_mode)) {
        return -1;
    }
    if (out_size != NULL) {
        *out_size = (uint64_t)st.st_size;
    }
    return 0;
}

int qa_copy_file(const char *src, const char *dst, char *err, size_t err_size)
{
    unsigned char *data = NULL;
    size_t size = 0;
    int rc;
    if (qa_read_file(src, &data, &size, err, err_size) != 0) {
        return -1;
    }
    rc = qa_write_file(dst, data, size, err, err_size);
    free(data);
    return rc;
}

static int ensure_dir_single(const char *path, char *err, size_t err_size)
{
    struct stat st;
    if (stat(path, &st) == 0) {
        if (S_ISDIR(st.st_mode)) {
            return 0;
        }
        if (err && err_size) {
            (void)snprintf(err, err_size, "'%s' exists and is not a directory", path);
        }
        return -1;
    }
    if (QA_MKDIR_ONE(path) != 0) {
        if (stat(path, &st) == 0 && S_ISDIR(st.st_mode)) {
            return 0;
        }
        if (err && err_size) {
            (void)snprintf(err, err_size, "cannot create directory '%s'", path);
        }
        return -1;
    }
    return 0;
}

int qa_ensure_dir(const char *path, char *err, size_t err_size)
{
    char tmp[2048];
    size_t len, i;
    if (path == NULL) {
        return -1;
    }
    len = strlen(path);
    if (len == 0 || len >= sizeof(tmp)) {
        if (err && err_size) {
            (void)snprintf(err, err_size, "directory path empty or too long");
        }
        return -1;
    }
    memcpy(tmp, path, len + 1u);
    for (i = 1; i < len; ++i) {
        if (tmp[i] == '/' || tmp[i] == '\\') {
            char saved;
            if (tmp[i - 1] == ':' || tmp[i - 1] == '/' || tmp[i - 1] == '\\') {
                continue;
            }
            saved = tmp[i];
            tmp[i] = '\0';
            if (ensure_dir_single(tmp, err, err_size) != 0) {
                return -1;
            }
            tmp[i] = saved;
        }
    }
    return ensure_dir_single(tmp, err, err_size);
}

int qa_copy_dir(const char *src, const char *dst, char *err, size_t err_size)
{
    DIR *dir;
    struct dirent *entry;
    if (qa_ensure_dir(dst, err, err_size) != 0) {
        return -1;
    }
    dir = opendir(src);
    if (dir == NULL) {
        if (err && err_size) {
            (void)snprintf(err, err_size, "cannot list directory '%s'", src);
        }
        return -1;
    }
    while ((entry = readdir(dir)) != NULL) {
        char sp[2048];
        char dp[2048];
        struct stat st;
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        if (qa_path_join(sp, sizeof(sp), src, entry->d_name) != 0 ||
            qa_path_join(dp, sizeof(dp), dst, entry->d_name) != 0) {
            closedir(dir);
            if (err && err_size) {
                (void)snprintf(err, err_size, "path too long while copying '%s'", src);
            }
            return -1;
        }
        if (stat(sp, &st) != 0) {
            closedir(dir);
            if (err && err_size) {
                (void)snprintf(err, err_size, "cannot inspect '%s'", sp);
            }
            return -1;
        }
        if (S_ISDIR(st.st_mode)) {
            if (qa_copy_dir(sp, dp, err, err_size) != 0) {
                closedir(dir);
                return -1;
            }
        } else if (S_ISREG(st.st_mode)) {
            if (qa_copy_file(sp, dp, err, err_size) != 0) {
                closedir(dir);
                return -1;
            }
        }
    }
    closedir(dir);
    return 0;
}

int qa_chdir(const char *path, char *err, size_t err_size)
{
    if (QA_CHDIR(path) != 0) {
        if (err && err_size) {
            (void)snprintf(err, err_size, "cannot chdir to '%s' (errno %d)", path, errno);
        }
        return -1;
    }
    return 0;
}

int qa_getcwd(char *out, size_t out_size)
{
    if (QA_GETCWD(out, out_size) == NULL) {
        return -1;
    }
    return 0;
}

int qa_spawn(const char *exe, const char *const args[], char *err, size_t err_size)
{
    const char *argv[16];
    size_t n = 0;
    size_t i;
    if (exe == NULL || exe[0] == '\0') {
        if (err && err_size) {
            (void)snprintf(err, err_size, "empty executable path");
        }
        return -1;
    }
    argv[n++] = exe;
    if (args != NULL) {
        for (i = 0; args[i] != NULL && n + 1u < sizeof(argv) / sizeof(argv[0]); ++i) {
            argv[n++] = args[i];
        }
    }
    argv[n] = NULL;
    (void)printf("run:");
    for (i = 0; i < n; ++i) {
        (void)printf(" \"%s\"", argv[i]);
    }
    (void)printf("\n");
    (void)fflush(stdout);
#if defined(_WIN32)
    {
        char native[1200];
        size_t len = strlen(exe);
        if (len >= sizeof(native)) {
            if (err && err_size) {
                (void)snprintf(err, err_size, "executable path too long");
            }
            return -1;
        }
        for (i = 0; i <= len; ++i) {
            native[i] = exe[i] == '/' ? '\\' : exe[i];
        }
        {
            intptr_t rc = _spawnv(_P_WAIT, native, argv);
            if (rc < 0) {
                if (err && err_size) {
                    (void)snprintf(err, err_size, "spawn failed for '%s' (errno %d)", exe, errno);
                }
                return -1;
            }
            return (int)rc;
        }
    }
#else
    {
        pid_t pid = fork();
        if (pid < 0) {
            if (err && err_size) {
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
                if (err && err_size) {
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

int qa_run_generator(const char *synth_exe, const char *out_dir, char *err, size_t err_size)
{
    const char *args[3];
    int rc;
    args[0] = "--out";
    args[1] = out_dir;
    args[2] = NULL;
    rc = qa_spawn(synth_exe, args, err, err_size);
    if (rc < 0) {
        return -1;
    }
    if (rc != 0) {
        if (err && err_size) {
            (void)snprintf(err, err_size, "synth generator exited with code %d", rc);
        }
        return -1;
    }
    return 0;
}

int qa_ppm_build(uint32_t width, uint32_t height, const unsigned char *rgb, unsigned char **out,
                 size_t *out_size, char *err, size_t err_size)
{
    char header[96];
    int hlen;
    uint64_t raster;
    size_t total;
    unsigned char *buf;
    if (width == 0 || height == 0 || rgb == NULL) {
        if (err && err_size) {
            (void)snprintf(err, err_size, "invalid PPM build args");
        }
        return -1;
    }
    hlen = snprintf(header, sizeof(header), "P6\n%u %u\n255\n", (unsigned)width, (unsigned)height);
    if (hlen <= 0 || (size_t)hlen >= sizeof(header)) {
        return -1;
    }
    raster = (uint64_t)width * (uint64_t)height * 3u;
    total = (size_t)hlen + (size_t)raster;
    buf = (unsigned char *)malloc(total);
    if (buf == NULL) {
        return -1;
    }
    memcpy(buf, header, (size_t)hlen);
    memcpy(buf + hlen, rgb, (size_t)raster);
    *out = buf;
    *out_size = total;
    return 0;
}

int qa_ppm_parse_strict(const unsigned char *data, size_t size, uint32_t *out_width, uint32_t *out_height,
                        const unsigned char **out_raster, size_t *out_raster_size, char *err, size_t err_size)
{
    size_t pos = 0;
    uint64_t w = 0, h = 0;
    int digits;
    uint64_t raster;

#define QA_PPM_FAIL(msg)                                                                                          \
    do {                                                                                                          \
        if (err && err_size) {                                                                                    \
            (void)snprintf(err, err_size, "strict PPM: %s", (msg));                                               \
        }                                                                                                         \
        return -1;                                                                                                \
    } while (0)

    if (size < 4 || data[0] != 'P' || data[1] != '6' || data[2] != '\n') {
        QA_PPM_FAIL("missing P6 newline header");
    }
    pos = 3;
    digits = 0;
    while (pos < size && data[pos] >= '0' && data[pos] <= '9') {
        w = w * 10u + (uint64_t)(data[pos] - '0');
        if (w > 0xffffffffu) {
            QA_PPM_FAIL("width overflow");
        }
        ++pos;
        ++digits;
    }
    if (digits == 0 || pos >= size || data[pos] != ' ') {
        QA_PPM_FAIL("bad width separator");
    }
    ++pos;
    digits = 0;
    while (pos < size && data[pos] >= '0' && data[pos] <= '9') {
        h = h * 10u + (uint64_t)(data[pos] - '0');
        if (h > 0xffffffffu) {
            QA_PPM_FAIL("height overflow");
        }
        ++pos;
        ++digits;
    }
    if (digits == 0 || pos + 5u > size || data[pos] != '\n' || data[pos + 1] != '2' || data[pos + 2] != '5' ||
        data[pos + 3] != '5' || data[pos + 4] != '\n') {
        QA_PPM_FAIL("bad height/maxval line");
    }
    pos += 5u;
    if (w == 0 || h == 0) {
        QA_PPM_FAIL("zero dimension");
    }
    raster = w * h * 3u;
    if ((uint64_t)(size - pos) != raster) {
        QA_PPM_FAIL("raster size mismatch");
    }
    if (out_width) {
        *out_width = (uint32_t)w;
    }
    if (out_height) {
        *out_height = (uint32_t)h;
    }
    if (out_raster) {
        *out_raster = data + pos;
    }
    if (out_raster_size) {
        *out_raster_size = (size_t)raster;
    }
    return 0;
#undef QA_PPM_FAIL
}

void qa_images_free(qa_images *images)
{
    size_t i;
    if (images == NULL) {
        return;
    }
    for (i = 0; i < images->count; ++i) {
        free(images->frames[i].data);
        images->frames[i].data = NULL;
    }
    free(images->frames);
    images->frames = NULL;
    images->count = 0;
}

static int copy_frame_from_view(const isp_eval_frame_view *view, qa_image *img, char *err, size_t err_size)
{
    uint32_t y, x;
    if (view->format == ISP_EVAL_PIX_NV12) {
        uint32_t y_bytes = view->width * view->height;
        uint32_t uv_bytes = view->width * (view->height / 2u);
        img->data = (unsigned char *)malloc((size_t)y_bytes + uv_bytes);
        if (img->data == NULL) {
            if (err && err_size) (void)snprintf(err, err_size, "out of memory copying NV12 frame");
            return -1;
        }
        img->data_size = (size_t)y_bytes + uv_bytes;
        img->stride_y = view->width;
        img->stride_uv = view->width;
        for (y = 0; y < view->height; ++y) {
            memcpy(img->data + (size_t)y * view->width, view->data[0] + (size_t)y * view->stride[0], view->width);
        }
        for (y = 0; y < view->height / 2u; ++y) {
            memcpy(img->data + y_bytes + (size_t)y * view->width, view->data[1] + (size_t)y * view->stride[1],
                   view->width);
        }
        (void)x;
        return 0;
    }
    if (view->format == ISP_EVAL_PIX_RGB24) {
        size_t total = (size_t)view->width * view->height * 3u;
        img->data = (unsigned char *)malloc(total);
        if (img->data == NULL) {
            if (err && err_size) (void)snprintf(err, err_size, "out of memory copying RGB frame");
            return -1;
        }
        img->data_size = total;
        img->stride_y = view->width * 3u;
        img->stride_uv = 0u;
        for (y = 0; y < view->height; ++y) {
            memcpy(img->data + (size_t)y * view->width * 3u,
                   view->data[0] + (size_t)y * view->stride[0], (size_t)view->width * 3u);
        }
        return 0;
    }
    if (err && err_size) {
        (void)snprintf(err, err_size, "unsupported frame format %d", (int)view->format);
    }
    return -1;
}

int qa_source_read_all(const isp_eval_source_spec *spec, isp_eval_source_info *info_out, qa_images *out,
                       char *err, size_t err_size)
{
    isp_eval_source *source = NULL;
    isp_eval_error lerr;
    isp_eval_source_info info;
    isp_eval_status st;
    qa_images images;
    size_t i;
    unsigned char *first_copy = NULL;
    size_t first_copy_size = 0;
    uint32_t first_w = 0, first_h = 0;

    memset(&images, 0, sizeof(images));
    if (out == NULL) {
        if (err && err_size) (void)snprintf(err, err_size, "null out images");
        return -1;
    }
    memset(out, 0, sizeof(*out));
    isp_eval_error_clear(&lerr);
    st = isp_eval_file_source_open(spec, &source, &lerr);
    if (st != ISP_EVAL_OK) {
        if (err && err_size) {
            (void)snprintf(err, err_size, "file source open failed (%s): %s", isp_eval_status_name(st), lerr.message);
        }
        return -1;
    }
    isp_eval_error_clear(&lerr);
    st = isp_eval_source_get_info(source, &info, &lerr);
    if (st != ISP_EVAL_OK) {
        if (err && err_size) (void)snprintf(err, err_size, "source get_info failed: %s", lerr.message);
        isp_eval_source_close(source);
        return -1;
    }
    if (info.format != spec->format || info.width != spec->width || info.height != spec->height ||
        info.frame_count != spec->frames || info.range != spec->range || info.matrix != spec->matrix) {
        if (err && err_size) {
            (void)snprintf(err, err_size,
                           "source info mismatch: got %d %ux%u x%u range=%d matrix=%d, spec %d %ux%u x%u range=%d matrix=%d",
                           (int)info.format, (unsigned)info.width, (unsigned)info.height, (unsigned)info.frame_count,
                           (int)info.range, (int)info.matrix, (int)spec->format, (unsigned)spec->width,
                           (unsigned)spec->height, (unsigned)spec->frames, (int)spec->range, (int)spec->matrix);
        }
        isp_eval_source_close(source);
        return -1;
    }
    if (info.frame_count == 0 || info.frame_count > 4096u) {
        if (err && err_size) (void)snprintf(err, err_size, "implausible frame count %u", (unsigned)info.frame_count);
        isp_eval_source_close(source);
        return -1;
    }
    images.frames = (qa_image *)calloc(info.frame_count, sizeof(qa_image));
    if (images.frames == NULL) {
        if (err && err_size) (void)snprintf(err, err_size, "out of memory for frames");
        isp_eval_source_close(source);
        return -1;
    }
    images.count = info.frame_count;
    for (i = 0; i < info.frame_count; ++i) {
        isp_eval_frame_view view;
        qa_image *img = &images.frames[i];
        isp_eval_error_clear(&lerr);
        st = isp_eval_source_next(source, &view, &lerr);
        if (st != ISP_EVAL_OK) {
            if (err && err_size) {
                (void)snprintf(err, err_size, "frame %lu next failed (%s): %s", (unsigned long)i,
                               isp_eval_status_name(st), lerr.message);
            }
            qa_images_free(&images);
            isp_eval_source_close(source);
            return -1;
        }
        isp_eval_error_clear(&lerr);
        st = isp_eval_frame_validate(&view, &lerr);
        if (st != ISP_EVAL_OK) {
            if (err && err_size) {
                (void)snprintf(err, err_size, "frame %lu validate failed: %s", (unsigned long)i, lerr.message);
            }
            qa_images_free(&images);
            isp_eval_source_close(source);
            return -1;
        }
        if (view.format != info.format || view.width != info.width || view.height != info.height ||
            view.range != info.range || view.matrix != info.matrix) {
            if (err && err_size) {
                (void)snprintf(err, err_size, "frame %lu metadata differs from source info", (unsigned long)i);
            }
            qa_images_free(&images);
            isp_eval_source_close(source);
            return -1;
        }
        if (view.format == ISP_EVAL_PIX_NV12) {
            if (view.data[0] == NULL || view.data[1] == NULL || view.stride[0] != spec->stride_y ||
                view.stride[1] != spec->stride_uv) {
                if (err && err_size) {
                    (void)snprintf(err, err_size, "frame %lu NV12 pointer/stride mismatch", (unsigned long)i);
                }
                qa_images_free(&images);
                isp_eval_source_close(source);
                return -1;
            }
        } else {
            if (view.data[0] == NULL || view.data[1] != NULL || view.stride[1] != 0u ||
                view.stride[0] != spec->stride_y) {
                if (err && err_size) {
                    (void)snprintf(err, err_size, "frame %lu RGB pointer/stride mismatch", (unsigned long)i);
                }
                qa_images_free(&images);
                isp_eval_source_close(source);
                return -1;
            }
        }
        img->format = view.format;
        img->width = view.width;
        img->height = view.height;
        img->range = view.range;
        img->matrix = view.matrix;
        if (copy_frame_from_view(&view, img, err, err_size) != 0) {
            qa_images_free(&images);
            isp_eval_source_close(source);
            return -1;
        }
    }
    isp_eval_error_clear(&lerr);
    st = isp_eval_source_next(source, &(isp_eval_frame_view){0}, &lerr);
    if (st != ISP_EVAL_EOF) {
        if (err && err_size) {
            (void)snprintf(err, err_size, "expected EOF after %u frames, got %s", (unsigned)info.frame_count,
                           isp_eval_status_name(st));
        }
        qa_images_free(&images);
        isp_eval_source_close(source);
        return -1;
    }
    /* Verify reset() re-reads frame 0 identically. */
    if (images.count > 0) {
        first_copy_size = images.frames[0].data_size;
        first_w = images.frames[0].width;
        first_h = images.frames[0].height;
        first_copy = (unsigned char *)malloc(first_copy_size);
        if (first_copy != NULL) {
            memcpy(first_copy, images.frames[0].data, first_copy_size);
        }
    }
    isp_eval_error_clear(&lerr);
    st = isp_eval_source_reset(source, &lerr);
    if (st != ISP_EVAL_OK) {
        if (err && err_size) (void)snprintf(err, err_size, "source reset failed: %s", lerr.message);
        free(first_copy);
        qa_images_free(&images);
        isp_eval_source_close(source);
        return -1;
    }
    {
        isp_eval_frame_view view;
        qa_image check;
        memset(&check, 0, sizeof(check));
        isp_eval_error_clear(&lerr);
        st = isp_eval_source_next(source, &view, &lerr);
        if (st != ISP_EVAL_OK) {
            if (err && err_size) (void)snprintf(err, err_size, "next after reset failed: %s", lerr.message);
            free(first_copy);
            qa_images_free(&images);
            isp_eval_source_close(source);
            return -1;
        }
        check.format = view.format;
        check.width = view.width;
        check.height = view.height;
        check.range = view.range;
        check.matrix = view.matrix;
        if (copy_frame_from_view(&view, &check, err, err_size) != 0) {
            free(first_copy);
            qa_images_free(&images);
            isp_eval_source_close(source);
            return -1;
        }
        if (first_copy != NULL &&
            (check.data_size != first_copy_size || check.width != first_w || check.height != first_h ||
             memcmp(check.data, first_copy, first_copy_size) != 0)) {
            if (err && err_size) (void)snprintf(err, err_size, "frame after reset differs from frame 0");
            free(check.data);
            free(first_copy);
            qa_images_free(&images);
            isp_eval_source_close(source);
            return -1;
        }
        free(check.data);
    }
    free(first_copy);
    isp_eval_source_close(source);
    *out = images;
    if (info_out != NULL) {
        *info_out = info;
    }
    return 0;
}

uint8_t qa_img_y(const qa_image *img, uint32_t x, uint32_t y)
{
    return img->data[(size_t)y * img->width + x];
}

uint8_t qa_img_u(const qa_image *img, uint32_t x, uint32_t y)
{
    size_t y_bytes = (size_t)img->width * img->height;
    size_t uv_off = (size_t)(y / 2u) * img->width + (size_t)(x / 2u) * 2u;
    return img->data[y_bytes + uv_off];
}

uint8_t qa_img_v(const qa_image *img, uint32_t x, uint32_t y)
{
    size_t y_bytes = (size_t)img->width * img->height;
    size_t uv_off = (size_t)(y / 2u) * img->width + (size_t)(x / 2u) * 2u + 1u;
    return img->data[y_bytes + uv_off];
}

const unsigned char *qa_img_rgb(const qa_image *img, uint32_t x, uint32_t y)
{
    return img->data + ((size_t)y * img->width + x) * 3u;
}
