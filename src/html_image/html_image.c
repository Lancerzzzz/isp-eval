/*
 * v0.6 offline visual report - local crop image embedding stream.
 *
 * Implements isp_eval_html_load_crop_images() from include/isp_eval/html_report.h:
 *   - Reads ONLY the four PPM P6 crop files referenced by report->crops[]
 *     under <input_dir>/crops/ (regular files, no symlinks/reparse points).
 *   - Re-validates every crop reference against the frozen form
 *     "crops/<roi>_{off,on,ab,diff}.ppm" with a safe ROI name before opening.
 *   - Enforces source byte / dimension / pixel / data URI limits; a missing,
 *     unreadable, malformed or oversize individual crop becomes an honest
 *     present=false entry with a short path-free reason and processing
 *     continues. Only bad arguments, out-of-memory or the cumulative embedded
 *     data URI limit is fatal.
 *   - Converts RGB8 PPM pixels losslessly (no scaling, no channel changes, no
 *     alpha) into a minimal valid PNG using stored (uncompressed) deflate
 *     blocks, then base64-encodes it as a data:image/png;base64,... URI.
 *
 * Pure C11 + standard C library; platform file-metadata calls are isolated
 * below (Win32 handles / POSIX open+fstat) to refuse symlinks and reparse
 * points without following them. No file is ever written and no unrelated
 * file is opened or listed.
 */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#endif

#include "isp_eval/html_report.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <wchar.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#define CROP_KIND_COUNT 4u
#define CROP_ROI_NAME_MAX 63u
#define CROP_FILENAME_MAX 72u /* 63 + "_" + "diff" + ".ppm" */

#define PNG_URI_PREFIX "data:image/png;base64,"
#define PNG_URI_PREFIX_LEN ((size_t)(sizeof(PNG_URI_PREFIX) - 1u))

static const char *const k_crop_suffixes[CROP_KIND_COUNT] = {"off", "on", "ab", "diff"};

typedef enum crop_read_result {
    CROP_READ_OK = 0,
    CROP_READ_FAIL = 1,
    CROP_READ_NO_MEMORY = 2
} crop_read_result;

/* ------------------------------------------------------------------------- */
/* Small helpers                                                             */
/* ------------------------------------------------------------------------- */

static isp_eval_status load_fail(isp_eval_error *err, isp_eval_status status, const char *message)
{
    return isp_eval_error_set(err, status, message);
}

static bool crop_name_valid(const char *name, size_t cap, size_t *out_len)
{
    const char *nul;
    size_t len;
    size_t i;

    if (name == NULL || cap == 0u) {
        return false;
    }
    nul = (const char *)memchr(name, '\0', cap);
    if (nul == NULL) {
        return false;
    }
    len = (size_t)(nul - name);
    if (len == 0u || len > CROP_ROI_NAME_MAX) {
        return false;
    }
    for (i = 0; i < len; ++i) {
        unsigned char c = (unsigned char)name[i];
        bool ok = (c >= (unsigned char)'A' && c <= (unsigned char)'Z') ||
                  (c >= (unsigned char)'a' && c <= (unsigned char)'z') ||
                  (c >= (unsigned char)'0' && c <= (unsigned char)'9') || c == (unsigned char)'_' ||
                  c == (unsigned char)'-';
        if (!ok) {
            return false;
        }
    }
    if (out_len != NULL) {
        *out_len = len;
    }
    return true;
}

/*
 * Build the only reference form accepted for this crop kind:
 *   crops/<roi>_<off|on|ab|diff>.ppm
 * roi_len must be <= CROP_ROI_NAME_MAX; out capacity must be >= 80.
 */
static size_t build_expected_ref(char *out, size_t cap, const char *roi, size_t roi_len, const char *suffix)
{
    size_t suffix_len = strlen(suffix);
    size_t total = 6u + roi_len + 1u + suffix_len + 4u; /* "crops/" + roi + "_" + suffix + ".ppm" */

    if (out == NULL || cap == 0u || total >= cap) {
        return (size_t)-1;
    }
    memcpy(out, "crops/", 6u);
    memcpy(out + 6u, roi, roi_len);
    out[6u + roi_len] = '_';
    memcpy(out + 6u + roi_len + 1u, suffix, suffix_len);
    memcpy(out + 6u + roi_len + 1u + suffix_len, ".ppm", 4u);
    out[total] = '\0';
    return total;
}

static bool fixed_ref_equals(const char *ref, size_t cap, const char *expected, size_t expected_len)
{
    const char *nul;

    if (ref == NULL || expected == NULL) {
        return false;
    }
    nul = (const char *)memchr(ref, '\0', cap);
    if (nul == NULL) {
        return false;
    }
    if ((size_t)(nul - ref) != expected_len) {
        return false;
    }
    return expected_len == 0u || memcmp(ref, expected, expected_len) == 0;
}

static void set_image_error(isp_eval_html_image *image, const char *reason)
{
    image->present = false;
    image->mime[0] = '\0';
    image->width = 0u;
    image->height = 0u;
    image->data_uri = NULL;
    if (reason == NULL || reason[0] == '\0') {
        reason = "crop image unavailable";
    }
    if (!isp_eval_html_copy_text(image->error, sizeof(image->error), reason)) {
        image->error[0] = '\0';
    }
}

static bool path_is_sep(char c)
{
#ifdef _WIN32
    return c == '/' || c == '\\';
#else
    return c == '/';
#endif
}

/* Refuse UNC/remote prefixes and Windows device-path prefixes. */
static bool input_dir_is_remote_or_device(const char *path)
{
    if (path == NULL || path[0] == '\0') {
        return false;
    }
    if (path_is_sep(path[0]) && path_is_sep(path[1])) {
        return true;
    }
    return false;
}

/* ------------------------------------------------------------------------- */
/* Secure local crop file reader (platform specific metadata checks)          */
/* ------------------------------------------------------------------------- */

typedef struct crop_reader {
#ifdef _WIN32
    wchar_t *crops_dir;
    wchar_t *prefix;    /* "<base>\\crops\\" */
    wchar_t *file_path; /* reusable buffer */
    size_t file_cap;    /* wchar_t capacity */
#else
    char *crops_dir;
    char *prefix;    /* "<base>/crops/" */
    char *file_path; /* reusable buffer */
    size_t file_cap; /* byte capacity */
#endif
} crop_reader;

static void crop_reader_free(crop_reader *reader)
{
    if (reader == NULL) {
        return;
    }
#ifdef _WIN32
    free(reader->crops_dir);
    free(reader->prefix);
    free(reader->file_path);
#else
    free(reader->crops_dir);
    free(reader->prefix);
    free(reader->file_path);
#endif
    memset(reader, 0, sizeof(*reader));
}

#ifdef _WIN32

static wchar_t *win_convert_path(const char *text, bool *out_oom)
{
    int needed;
    wchar_t *wide;

    *out_oom = false;
    needed = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, NULL, 0);
    if (needed <= 0) {
        needed = MultiByteToWideChar(CP_ACP, 0, text, -1, NULL, 0);
        if (needed <= 0) {
            return NULL;
        }
        if ((size_t)needed > ((size_t)-1) / sizeof(wchar_t)) {
            *out_oom = true;
            return NULL;
        }
        wide = (wchar_t *)malloc((size_t)needed * sizeof(wchar_t));
        if (wide == NULL) {
            *out_oom = true;
            return NULL;
        }
        if (MultiByteToWideChar(CP_ACP, 0, text, -1, wide, needed) <= 0) {
            free(wide);
            return NULL;
        }
        return wide;
    }
    if ((size_t)needed > ((size_t)-1) / sizeof(wchar_t)) {
        *out_oom = true;
        return NULL;
    }
    wide = (wchar_t *)malloc((size_t)needed * sizeof(wchar_t));
    if (wide == NULL) {
        *out_oom = true;
        return NULL;
    }
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, wide, needed) <= 0) {
        free(wide);
        return NULL;
    }
    return wide;
}

static isp_eval_status crop_reader_init(crop_reader *reader, const char *input_dir, isp_eval_error *err)
{
    wchar_t *base = NULL;
    size_t len;
    size_t i;
    size_t needs_sep;
    size_t crops_len;
    size_t prefix_len;
    bool oom = false;
    wchar_t *crops_dir = NULL;
    wchar_t *prefix = NULL;
    wchar_t *file_path = NULL;

    memset(reader, 0, sizeof(*reader));
    base = win_convert_path(input_dir, &oom);
    if (base == NULL) {
        if (oom) {
            return load_fail(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory converting crop directory path");
        }
        return load_fail(err, ISP_EVAL_ERR_INVALID_ARG, "crop directory path is not valid text");
    }
    len = wcslen(base);
    for (i = 0; i < len; ++i) {
        if (base[i] == L'/') {
            base[i] = L'\\';
        }
    }
    while (len > 1u && base[len - 1u] == L'\\') {
        if (len == 3u && base[1] == L':') {
            break;
        }
        base[--len] = L'\0';
    }
    needs_sep = (len > 0u && base[len - 1u] != L'\\') ? 1u : 0u;
    if (len > ((size_t)-1) / sizeof(wchar_t) - 16u) {
        free(base);
        return load_fail(err, ISP_EVAL_ERR_INVALID_ARG, "crop directory path is too long");
    }
    crops_len = len + needs_sep + 5u; /* "<base>\crops" excluding NUL */
    prefix_len = crops_len + 1u;      /* trailing '\' */
    if (prefix_len > ((size_t)-1) / sizeof(wchar_t) - CROP_FILENAME_MAX - 2u) {
        free(base);
        return load_fail(err, ISP_EVAL_ERR_INVALID_ARG, "crop directory path is too long");
    }
    crops_dir = (wchar_t *)malloc((crops_len + 1u) * sizeof(wchar_t));
    prefix = (wchar_t *)malloc((prefix_len + 1u) * sizeof(wchar_t));
    reader->file_cap = prefix_len + CROP_FILENAME_MAX + 1u;
    file_path = (wchar_t *)malloc(reader->file_cap * sizeof(wchar_t));
    if (crops_dir == NULL || prefix == NULL || file_path == NULL) {
        free(base);
        free(crops_dir);
        free(prefix);
        free(file_path);
        return load_fail(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory preparing crop directory paths");
    }
    memcpy(crops_dir, base, len * sizeof(wchar_t));
    if (needs_sep) {
        crops_dir[len] = L'\\';
    }
    memcpy(crops_dir + len + needs_sep, L"crops", 6u * sizeof(wchar_t));
    memcpy(prefix, crops_dir, crops_len * sizeof(wchar_t));
    prefix[crops_len] = L'\\';
    prefix[prefix_len] = L'\0';
    free(base);
    reader->crops_dir = crops_dir;
    reader->prefix = prefix;
    reader->file_path = file_path;
    return ISP_EVAL_OK;
}

static bool win_check_crops_dir(const wchar_t *crops_dir, const char **reason)
{
    HANDLE h;
    FILE_ATTRIBUTE_TAG_INFO info;
    DWORD attrs;

    if (GetFileAttributesW(crops_dir) == INVALID_FILE_ATTRIBUTES) {
        DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) {
            *reason = "crops directory missing";
        } else if (e == ERROR_ACCESS_DENIED) {
            *reason = "crops directory is not readable";
        } else {
            *reason = "crops directory cannot be accessed";
        }
        return false;
    }
    h = CreateFileW(crops_dir, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                    OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) {
            *reason = "crops directory missing";
        } else if (e == ERROR_ACCESS_DENIED) {
            *reason = "crops directory is not readable";
        } else {
            *reason = "crops directory cannot be opened";
        }
        return false;
    }
    if (!GetFileInformationByHandleEx(h, FileAttributeTagInfo, &info, sizeof(info))) {
        CloseHandle(h);
        *reason = "crops directory metadata cannot be read";
        return false;
    }
    CloseHandle(h);
    attrs = info.FileAttributes;
    if ((attrs & FILE_ATTRIBUTE_REPARSE_POINT) != 0u) {
        *reason = "crops directory is a symlink or reparse point";
        return false;
    }
    if ((attrs & FILE_ATTRIBUTE_DIRECTORY) == 0u) {
        *reason = "crops path is not a directory";
        return false;
    }
    return true;
}

static crop_read_result win_read_crop_file(const wchar_t *path, uint8_t **out_buf, size_t *out_len,
                                           const char **reason)
{
    HANDLE h;
    FILE_ATTRIBUTE_TAG_INFO info;
    LARGE_INTEGER size;
    uint64_t total;
    size_t n;
    uint8_t *buf;
    size_t got = 0;

    *out_buf = NULL;
    *out_len = 0u;
    h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING,
                    FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) {
            *reason = "crop file missing";
        } else if (e == ERROR_ACCESS_DENIED) {
            *reason = "crop file is not readable";
        } else {
            *reason = "crop file cannot be opened";
        }
        return CROP_READ_FAIL;
    }
    if (!GetFileInformationByHandleEx(h, FileAttributeTagInfo, &info, sizeof(info))) {
        CloseHandle(h);
        *reason = "crop file metadata cannot be read";
        return CROP_READ_FAIL;
    }
    if ((info.FileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0u) {
        CloseHandle(h);
        *reason = "crop file is a symlink or reparse point";
        return CROP_READ_FAIL;
    }
    if ((info.FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0u || GetFileType(h) != FILE_TYPE_DISK) {
        CloseHandle(h);
        *reason = "crop path is not a regular file";
        return CROP_READ_FAIL;
    }
    if (!GetFileSizeEx(h, &size)) {
        CloseHandle(h);
        *reason = "crop file size cannot be determined";
        return CROP_READ_FAIL;
    }
    if (size.QuadPart < 0) {
        CloseHandle(h);
        *reason = "crop file size is invalid";
        return CROP_READ_FAIL;
    }
    total = (uint64_t)size.QuadPart;
    if (total > (uint64_t)ISP_EVAL_HTML_MAX_IMAGE_SOURCE_BYTES) {
        CloseHandle(h);
        *reason = "crop file exceeds maximum source size limit";
        return CROP_READ_FAIL;
    }
    n = (size_t)total;
    buf = (uint8_t *)malloc(n > 0u ? n : 1u);
    if (buf == NULL) {
        CloseHandle(h);
        *reason = "out of memory reading crop image";
        return CROP_READ_NO_MEMORY;
    }
    while (got < n) {
        size_t remaining = n - got;
        DWORD chunk = remaining > 0x40000000u ? 0x40000000u : (DWORD)remaining;
        DWORD read_now = 0;
        if (!ReadFile(h, buf + got, chunk, &read_now, NULL)) {
            CloseHandle(h);
            free(buf);
            *reason = "crop file is not readable";
            return CROP_READ_FAIL;
        }
        if (read_now == 0u) {
            break;
        }
        got += (size_t)read_now;
    }
    CloseHandle(h);
    if (got != n) {
        free(buf);
        *reason = "crop file changed while reading";
        return CROP_READ_FAIL;
    }
    if (n == 0u) {
        buf[0] = 0u;
    }
    *out_buf = buf;
    *out_len = n;
    return CROP_READ_OK;
}

static crop_read_result read_crop_bytes(crop_reader *reader, const char *roi, size_t roi_len, const char *suffix,
                                        uint8_t **out_buf, size_t *out_len, const char **reason)
{
    size_t prefix_len = wcslen(reader->prefix);
    size_t pos = prefix_len;
    size_t i;
    size_t suffix_len = strlen(suffix);

    *out_buf = NULL;
    *out_len = 0u;
    *reason = NULL;
    if (pos + roi_len + 1u + suffix_len + 4u + 1u > reader->file_cap) {
        *reason = "crop file name is too long";
        return CROP_READ_FAIL;
    }
    if (!win_check_crops_dir(reader->crops_dir, reason)) {
        return CROP_READ_FAIL;
    }
    memcpy(reader->file_path, reader->prefix, prefix_len * sizeof(wchar_t));
    for (i = 0; i < roi_len; ++i) {
        reader->file_path[pos++] = (wchar_t)(unsigned char)roi[i];
    }
    reader->file_path[pos++] = L'_';
    for (i = 0; i < suffix_len; ++i) {
        reader->file_path[pos++] = (wchar_t)(unsigned char)suffix[i];
    }
    memcpy(reader->file_path + pos, L".ppm", 5u * sizeof(wchar_t));
    return win_read_crop_file(reader->file_path, out_buf, out_len, reason);
}

#else /* POSIX */

#ifndef O_NOFOLLOW
#error "O_NOFOLLOW is required to reject symlinked crop paths"
#endif

static isp_eval_status crop_reader_init(crop_reader *reader, const char *input_dir, isp_eval_error *err)
{
    size_t len = strlen(input_dir);
    size_t trimmed = len;
    size_t needs_sep;
    size_t crops_len;
    size_t prefix_len;
    char *crops_dir;
    char *prefix;
    char *file_path;

    memset(reader, 0, sizeof(*reader));
    while (trimmed > 1u && input_dir[trimmed - 1u] == '/') {
        --trimmed;
    }
    needs_sep = (trimmed > 0u && input_dir[trimmed - 1u] != '/') ? 1u : 0u;
    if (trimmed > ((size_t)-1) - 16u) {
        return load_fail(err, ISP_EVAL_ERR_INVALID_ARG, "crop directory path is too long");
    }
    crops_len = trimmed + needs_sep + 5u; /* "<base>/crops" excluding NUL */
    prefix_len = crops_len + 1u;          /* trailing '/' */
    if (prefix_len > ((size_t)-1) - CROP_FILENAME_MAX - 2u) {
        return load_fail(err, ISP_EVAL_ERR_INVALID_ARG, "crop directory path is too long");
    }
    crops_dir = (char *)malloc(crops_len + 1u);
    prefix = (char *)malloc(prefix_len + 1u);
    reader->file_cap = prefix_len + CROP_FILENAME_MAX + 1u;
    file_path = (char *)malloc(reader->file_cap);
    if (crops_dir == NULL || prefix == NULL || file_path == NULL) {
        free(crops_dir);
        free(prefix);
        free(file_path);
        return load_fail(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory preparing crop directory paths");
    }
    memcpy(crops_dir, input_dir, trimmed);
    if (needs_sep) {
        crops_dir[trimmed] = '/';
    }
    memcpy(crops_dir + trimmed + needs_sep, "crops", 6u);
    memcpy(prefix, crops_dir, crops_len);
    prefix[crops_len] = '/';
    prefix[prefix_len] = '\0';
    reader->crops_dir = crops_dir;
    reader->prefix = prefix;
    reader->file_path = file_path;
    return ISP_EVAL_OK;
}

static bool posix_check_crops_dir(const char *crops_dir, const char **reason)
{
    struct stat st;
    int fd;

    fd = open(crops_dir, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) {
        int e = errno;
        if (e == ELOOP) {
            *reason = "crops directory is a symlink or reparse point";
        } else if (e == ENOENT || e == ENOTDIR) {
            *reason = "crops directory missing";
        } else if (e == EACCES) {
            *reason = "crops directory is not readable";
        } else {
            *reason = "crops directory cannot be opened";
        }
        return false;
    }
    if (fstat(fd, &st) != 0) {
        close(fd);
        *reason = "crops directory metadata cannot be read";
        return false;
    }
    close(fd);
    if (!S_ISDIR(st.st_mode)) {
        *reason = "crops path is not a directory";
        return false;
    }
    return true;
}

static crop_read_result posix_read_crop_file(const char *path, uint8_t **out_buf, size_t *out_len,
                                             const char **reason)
{
    int fd;
    struct stat st;
    uint64_t total;
    size_t n;
    uint8_t *buf;
    size_t got = 0u;

    *out_buf = NULL;
    *out_len = 0u;
    fd = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) {
        int e = errno;
        if (e == ELOOP) {
            *reason = "crop file is a symlink or reparse point";
        } else if (e == ENOENT || e == ENOTDIR) {
            *reason = "crop file missing";
        } else if (e == EACCES) {
            *reason = "crop file is not readable";
        } else {
            *reason = "crop file cannot be opened";
        }
        return CROP_READ_FAIL;
    }
    if (fstat(fd, &st) != 0) {
        close(fd);
        *reason = "crop file metadata cannot be read";
        return CROP_READ_FAIL;
    }
    if (!S_ISREG(st.st_mode)) {
        close(fd);
        *reason = "crop path is not a regular file";
        return CROP_READ_FAIL;
    }
    if (st.st_size < 0) {
        close(fd);
        *reason = "crop file size is invalid";
        return CROP_READ_FAIL;
    }
    total = (uint64_t)st.st_size;
    if (total > (uint64_t)ISP_EVAL_HTML_MAX_IMAGE_SOURCE_BYTES) {
        close(fd);
        *reason = "crop file exceeds maximum source size limit";
        return CROP_READ_FAIL;
    }
    n = (size_t)total;
    buf = (uint8_t *)malloc(n > 0u ? n : 1u);
    if (buf == NULL) {
        close(fd);
        *reason = "out of memory reading crop image";
        return CROP_READ_NO_MEMORY;
    }
    while (got < n) {
        ssize_t amount = read(fd, buf + got, n - got);
        if (amount < 0) {
            if (errno == EINTR) {
                continue;
            }
            close(fd);
            free(buf);
            *reason = "crop file is not readable";
            return CROP_READ_FAIL;
        }
        if (amount == 0) {
            break;
        }
        got += (size_t)amount;
    }
    close(fd);
    if (got != n) {
        free(buf);
        *reason = "crop file changed while reading";
        return CROP_READ_FAIL;
    }
    if (n == 0u) {
        buf[0] = 0u;
    }
    *out_buf = buf;
    *out_len = n;
    return CROP_READ_OK;
}

static crop_read_result read_crop_bytes(crop_reader *reader, const char *roi, size_t roi_len, const char *suffix,
                                        uint8_t **out_buf, size_t *out_len, const char **reason)
{
    size_t prefix_len = strlen(reader->prefix);
    size_t pos = prefix_len;
    size_t suffix_len = strlen(suffix);

    *out_buf = NULL;
    *out_len = 0u;
    *reason = NULL;
    if (pos + roi_len + 1u + suffix_len + 4u + 1u > reader->file_cap) {
        *reason = "crop file name is too long";
        return CROP_READ_FAIL;
    }
    if (!posix_check_crops_dir(reader->crops_dir, reason)) {
        return CROP_READ_FAIL;
    }
    memcpy(reader->file_path, reader->prefix, prefix_len);
    memcpy(reader->file_path + pos, roi, roi_len);
    pos += roi_len;
    reader->file_path[pos++] = '_';
    memcpy(reader->file_path + pos, suffix, suffix_len);
    pos += suffix_len;
    memcpy(reader->file_path + pos, ".ppm", 5u);
    return posix_read_crop_file(reader->file_path, out_buf, out_len, reason);
}

#endif /* _WIN32 */

/* ------------------------------------------------------------------------- */
/* PPM P6 parser (fixed RGB8, no comments, exact payload)                    */
/* ------------------------------------------------------------------------- */

static bool ppm_is_ws(uint8_t c)
{
    return c == (uint8_t)' ' || c == (uint8_t)'\t' || c == (uint8_t)'\r' || c == (uint8_t)'\n' ||
           c == (uint8_t)'\v' || c == (uint8_t)'\f';
}

typedef struct ppm_view {
    uint32_t width;
    uint32_t height;
    const uint8_t *pixels;
    size_t pixel_bytes;
    size_t raster_offset;
} ppm_view;

static bool ppm_parse_uint(const uint8_t *data, size_t len, size_t *pos, uint32_t *out, const char **reason)
{
    uint64_t value = 0u;

    while (*pos < len && ppm_is_ws(data[*pos])) {
        ++*pos;
    }
    if (*pos >= len) {
        *reason = "truncated PPM header";
        return false;
    }
    if (data[*pos] == (uint8_t)'#') {
        *reason = "PPM comments are not allowed";
        return false;
    }
    if (data[*pos] < (uint8_t)'0' || data[*pos] > (uint8_t)'9') {
        *reason = "invalid number in PPM header";
        return false;
    }
    while (*pos < len && data[*pos] >= (uint8_t)'0' && data[*pos] <= (uint8_t)'9') {
        value = value * 10u + (uint64_t)(data[*pos] - (uint8_t)'0');
        if (value > (uint64_t)UINT32_MAX) {
            *reason = "PPM header number out of range";
            return false;
        }
        ++*pos;
    }
    *out = (uint32_t)value;
    return true;
}

static bool ppm_require_delimiter(const uint8_t *data, size_t len, size_t pos, const char **reason)
{
    if (pos >= len) {
        *reason = "truncated PPM header";
        return false;
    }
    if (data[pos] == (uint8_t)'#') {
        *reason = "PPM comments are not allowed";
        return false;
    }
    if (!ppm_is_ws(data[pos])) {
        *reason = "invalid separator in PPM header";
        return false;
    }
    return true;
}

static bool ppm_parse(const uint8_t *data, size_t len, ppm_view *out, const char **reason)
{
    size_t pos = 0u;
    uint32_t width = 0u;
    uint32_t height = 0u;
    uint32_t maxval = 0u;
    uint64_t pixel_count;
    uint64_t pixel_bytes;
    size_t actual;

    memset(out, 0, sizeof(*out));
    if (len < 2u) {
        *reason = "truncated PPM header";
        return false;
    }
    if (data[0] != (uint8_t)'P' || data[1] != (uint8_t)'6') {
        *reason = "unsupported PPM magic (expected P6)";
        return false;
    }
    pos = 2u;
    if (pos >= len) {
        *reason = "truncated PPM header";
        return false;
    }
    if (data[pos] == (uint8_t)'#') {
        *reason = "PPM comments are not allowed";
        return false;
    }
    if (!ppm_is_ws(data[pos])) {
        *reason = "invalid byte after PPM magic";
        return false;
    }
    if (!ppm_parse_uint(data, len, &pos, &width, reason)) {
        return false;
    }
    if (!ppm_require_delimiter(data, len, pos, reason)) {
        return false;
    }
    if (!ppm_parse_uint(data, len, &pos, &height, reason)) {
        return false;
    }
    if (!ppm_require_delimiter(data, len, pos, reason)) {
        return false;
    }
    if (!ppm_parse_uint(data, len, &pos, &maxval, reason)) {
        return false;
    }
    if (!ppm_require_delimiter(data, len, pos, reason)) {
        return false;
    }
    if (maxval != 255u) {
        *reason = "PPM maxval must be 255";
        return false;
    }
    /* Exactly one whitespace byte follows maxval; payload starts immediately
     * after it even when the first pixel byte is whitespace or NUL. */
    pos += 1u;
    if (width == 0u || height == 0u) {
        *reason = "PPM dimensions must be non-zero";
        return false;
    }
    if (width > (uint32_t)ISP_EVAL_HTML_MAX_IMAGE_DIMENSION ||
        height > (uint32_t)ISP_EVAL_HTML_MAX_IMAGE_DIMENSION) {
        *reason = "PPM dimension exceeds maximum limit";
        return false;
    }
    pixel_count = (uint64_t)width * (uint64_t)height;
    if (pixel_count > (uint64_t)ISP_EVAL_HTML_MAX_IMAGE_PIXELS) {
        *reason = "PPM pixel count exceeds maximum limit";
        return false;
    }
    pixel_bytes = pixel_count * 3u;
    if (pixel_bytes > (uint64_t)((size_t)-1)) {
        *reason = "PPM pixel payload size is too large";
        return false;
    }
    actual = len - pos;
    if ((uint64_t)actual < pixel_bytes) {
        *reason = "PPM pixel payload is truncated";
        return false;
    }
    if ((uint64_t)actual > pixel_bytes) {
        *reason = "PPM pixel payload has trailing bytes";
        return false;
    }
    out->width = width;
    out->height = height;
    out->pixels = data + pos;
    out->pixel_bytes = (size_t)pixel_bytes;
    out->raster_offset = pos;
    return true;
}

/* ------------------------------------------------------------------------- */
/* Lossless PNG encoder (8-bit RGB, filter 0, stored deflate blocks)          */
/* ------------------------------------------------------------------------- */

#define PNG_SIGNATURE_LEN 8u
#define PNG_IHDR_CHUNK_LEN (12u + 13u)
#define PNG_IDAT_OVERHEAD 12u
#define PNG_IEND_CHUNK_LEN 12u
#define PNG_ZLIB_OVERHEAD 6u  /* 2-byte header + 4-byte Adler-32 */
#define PNG_STORED_BLOCK_OVERHEAD 5u
#define PNG_FIXED_OVERHEAD (PNG_SIGNATURE_LEN + PNG_IHDR_CHUNK_LEN + PNG_IDAT_OVERHEAD + PNG_IEND_CHUNK_LEN)
#define DEFLATE_STORED_MAX 65535u

static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)((v >> 24) & 0xFFu);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

static void put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void crc32_fill_table(uint32_t table[256])
{
    uint32_t n;

    for (n = 0u; n < 256u; ++n) {
        uint32_t c = n;
        unsigned int bit;
        for (bit = 0u; bit < 8u; ++bit) {
            c = (c & 1u) != 0u ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        }
        table[n] = c;
    }
}

static uint32_t crc32_compute(const uint8_t *data, size_t len)
{
    uint32_t table[256];
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;

    crc32_fill_table(table);
    for (i = 0u; i < len; ++i) {
        crc = table[(crc ^ data[i]) & 0xFFu] ^ (crc >> 8);
    }
    return ~crc;
}

typedef struct png_sizes {
    size_t row_bytes;
    size_t row_stride;
    size_t raw_len;
    size_t blocks;
    size_t png_len;
    size_t base64_len;
    size_t uri_len;
} png_sizes;

static bool png_compute_sizes(uint32_t width, uint32_t height, png_sizes *out)
{
    size_t row_bytes;
    size_t row_stride;
    size_t raw_len;
    size_t blocks;
    size_t png_len;
    size_t base64_len;
    size_t uri_len;

    if (width == 0u || height == 0u) {
        return false;
    }
    row_bytes = (size_t)width * 3u;
    row_stride = row_bytes + 1u;
    if ((size_t)height > ((size_t)-1) / row_stride) {
        return false;
    }
    raw_len = (size_t)height * row_stride;
    if (raw_len > ((size_t)-1) - ((size_t)DEFLATE_STORED_MAX - 1u)) {
        return false;
    }
    blocks = (raw_len + (size_t)DEFLATE_STORED_MAX - 1u) / (size_t)DEFLATE_STORED_MAX;
    if (raw_len > ((size_t)-1) - PNG_FIXED_OVERHEAD - PNG_ZLIB_OVERHEAD) {
        return false;
    }
    if (blocks > (((size_t)-1) - raw_len - PNG_FIXED_OVERHEAD - PNG_ZLIB_OVERHEAD) / PNG_STORED_BLOCK_OVERHEAD) {
        return false;
    }
    png_len = raw_len + blocks * PNG_STORED_BLOCK_OVERHEAD + PNG_FIXED_OVERHEAD + PNG_ZLIB_OVERHEAD;
    if (png_len > ((size_t)-1) - 2u || (png_len + 2u) / 3u > ((size_t)-1) / 4u) {
        return false;
    }
    base64_len = ((png_len + 2u) / 3u) * 4u;
    if (base64_len > ((size_t)-1) - PNG_URI_PREFIX_LEN) {
        return false;
    }
    uri_len = PNG_URI_PREFIX_LEN + base64_len;
    out->row_bytes = row_bytes;
    out->row_stride = row_stride;
    out->raw_len = raw_len;
    out->blocks = blocks;
    out->png_len = png_len;
    out->base64_len = base64_len;
    out->uri_len = uri_len;
    return true;
}

static void png_write_chunk(uint8_t *dst, const char type[4], const uint8_t *data, uint32_t data_len)
{
    uint8_t *crc_start;
    size_t crc_len;
    uint32_t crc;

    put_be32(dst, data_len);
    memcpy(dst + 4u, type, 4u);
    if (data_len > 0u && data != NULL) {
        memcpy(dst + 8u, data, (size_t)data_len);
    }
    crc_start = dst + 4u;
    crc_len = 4u + (size_t)data_len;
    crc = crc32_compute(crc_start, crc_len);
    put_be32(dst + 8u + (size_t)data_len, crc);
}

/*
 * Encode packed RGB8 pixels into a PNG with stored deflate blocks.
 * Output buffer has exactly sizes->png_len bytes; image rows remain in
 * top-to-bottom order and no pixel/channel value is modified.
 */
static void png_encode_rgb(const uint8_t *rgb, uint32_t width, uint32_t height, const png_sizes *sizes, uint8_t *out)
{
    static const uint8_t k_signature[PNG_SIGNATURE_LEN] = {0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au};
    uint8_t ihdr[13];
    uint8_t *cursor = out;
    uint8_t *idat_chunk;
    uint8_t *idat_data;
    size_t raw_written = 0u;
    size_t row_pos = 0u;
    size_t src_pos = 0u;
    size_t remaining;
    uint32_t adler_s1 = 1u;
    uint32_t adler_s2 = 0u;
    uint32_t adler;
    uint32_t idat_len;

    memcpy(cursor, k_signature, PNG_SIGNATURE_LEN);
    cursor += PNG_SIGNATURE_LEN;

    put_be32(ihdr, width);
    put_be32(ihdr + 4u, height);
    ihdr[8] = 8u;
    ihdr[9] = 2u;
    ihdr[10] = 0u;
    ihdr[11] = 0u;
    ihdr[12] = 0u;
    png_write_chunk(cursor, "IHDR", ihdr, 13u);
    cursor += PNG_IHDR_CHUNK_LEN;

    idat_chunk = cursor;
    idat_data = cursor + 8u;
    cursor = idat_data;
    cursor[0] = 0x78u;
    cursor[1] = 0x01u;
    cursor += 2u;

    remaining = sizes->raw_len;
    while (remaining > 0u) {
        size_t block_len = remaining > (size_t)DEFLATE_STORED_MAX ? (size_t)DEFLATE_STORED_MAX : remaining;
        size_t i;
        uint8_t final_block = remaining <= (size_t)DEFLATE_STORED_MAX ? 1u : 0u;
        cursor[0] = final_block;
        put_le16(cursor + 1u, (uint16_t)block_len);
        put_le16(cursor + 3u, (uint16_t)(~((uint16_t)block_len)));
        cursor += PNG_STORED_BLOCK_OVERHEAD;
        for (i = 0u; i < block_len; ++i) {
            uint8_t byte;
            if (row_pos == 0u) {
                byte = 0u;
                row_pos = 1u;
            } else {
                byte = rgb[src_pos++];
                ++row_pos;
                if (row_pos == sizes->row_stride) {
                    row_pos = 0u;
                }
            }
            *cursor++ = byte;
            adler_s1 += (uint32_t)byte;
            if (adler_s1 >= 65521u) {
                adler_s1 -= 65521u;
            }
            adler_s2 += adler_s1;
            if (adler_s2 >= 65521u) {
                adler_s2 -= 65521u;
            }
            ++raw_written;
        }
        remaining -= block_len;
    }
    adler = (adler_s2 << 16) | adler_s1;
    put_be32(cursor, adler);
    cursor += 4u;

    idat_len = (uint32_t)((size_t)(cursor - idat_data));
    put_be32(idat_chunk, idat_len);
    memcpy(idat_chunk + 4u, "IDAT", 4u);
    {
        uint32_t crc = crc32_compute(idat_chunk + 4u, 4u + (size_t)idat_len);
        put_be32(cursor, crc);
        cursor += 4u;
    }
    png_write_chunk(cursor, "IEND", NULL, 0u);
    cursor += PNG_IEND_CHUNK_LEN;
    (void)raw_written;
}

/* ------------------------------------------------------------------------- */
/* Base64                                                                    */
/* ------------------------------------------------------------------------- */

static char *png_data_uri_encode(const uint8_t *png, size_t png_len, const png_sizes *sizes)
{
    static const char k_b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char *uri;
    size_t src = 0u;
    size_t dst = PNG_URI_PREFIX_LEN;
    size_t full_groups = png_len / 3u;
    size_t tail = png_len % 3u;
    size_t g;

    uri = (char *)malloc(sizes->uri_len + 1u);
    if (uri == NULL) {
        return NULL;
    }
    memcpy(uri, PNG_URI_PREFIX, PNG_URI_PREFIX_LEN);
    for (g = 0u; g < full_groups; ++g) {
        uint32_t v = ((uint32_t)png[src] << 16) | ((uint32_t)png[src + 1u] << 8) | (uint32_t)png[src + 2u];
        uri[dst++] = k_b64[(v >> 18) & 0x3Fu];
        uri[dst++] = k_b64[(v >> 12) & 0x3Fu];
        uri[dst++] = k_b64[(v >> 6) & 0x3Fu];
        uri[dst++] = k_b64[v & 0x3Fu];
        src += 3u;
    }
    if (tail == 1u) {
        uint32_t v = (uint32_t)png[src] << 16;
        uri[dst++] = k_b64[(v >> 18) & 0x3Fu];
        uri[dst++] = k_b64[(v >> 12) & 0x3Fu];
        uri[dst++] = '=';
        uri[dst++] = '=';
    } else if (tail == 2u) {
        uint32_t v = ((uint32_t)png[src] << 16) | ((uint32_t)png[src + 1u] << 8);
        uri[dst++] = k_b64[(v >> 18) & 0x3Fu];
        uri[dst++] = k_b64[(v >> 12) & 0x3Fu];
        uri[dst++] = k_b64[(v >> 6) & 0x3Fu];
        uri[dst++] = '=';
    }
    uri[dst] = '\0';
    return uri;
}

/* ------------------------------------------------------------------------- */
/* Per-image loading/embedding                                               */
/* ------------------------------------------------------------------------- */

typedef enum embed_result {
    EMBED_OK = 0,
    EMBED_UNAVAILABLE = 1,
    EMBED_FATAL_NO_MEMORY = 2,
    EMBED_FATAL_TOTAL_LIMIT = 3
} embed_result;

static embed_result embed_one_crop(crop_reader *reader, const char *roi, size_t roi_len, size_t kind_index,
                                   size_t *io_total_image_bytes, isp_eval_html_image *image, const char **fatal_message)
{
    const char *suffix = k_crop_suffixes[kind_index];
    uint8_t *src = NULL;
    size_t src_len = 0u;
    const char *reason = NULL;
    crop_read_result read_status;
    ppm_view ppm;
    png_sizes sizes;
    uint8_t *png = NULL;
    char *uri = NULL;
    size_t total;

    read_status = read_crop_bytes(reader, roi, roi_len, suffix, &src, &src_len, &reason);
    if (read_status == CROP_READ_NO_MEMORY) {
        *fatal_message = "out of memory reading crop image";
        return EMBED_FATAL_NO_MEMORY;
    }
    if (read_status != CROP_READ_OK) {
        set_image_error(image, reason != NULL ? reason : "crop image unavailable");
        return EMBED_UNAVAILABLE;
    }
    if (!ppm_parse(src, src_len, &ppm, &reason)) {
        free(src);
        set_image_error(image, reason != NULL ? reason : "malformed PPM crop image");
        return EMBED_UNAVAILABLE;
    }
    if (!png_compute_sizes(ppm.width, ppm.height, &sizes)) {
        free(src);
        set_image_error(image, "crop image dimensions are invalid");
        return EMBED_UNAVAILABLE;
    }
    if (sizes.uri_len > (size_t)ISP_EVAL_HTML_MAX_IMAGE_DATA_URI_BYTES) {
        free(src);
        set_image_error(image, "embedded image data URI exceeds maximum size limit");
        return EMBED_UNAVAILABLE;
    }
    total = *io_total_image_bytes;
    if (total > (size_t)ISP_EVAL_HTML_MAX_TOTAL_IMAGE_BYTES ||
        sizes.uri_len > (size_t)ISP_EVAL_HTML_MAX_TOTAL_IMAGE_BYTES - total) {
        free(src);
        *fatal_message = "total embedded image data exceeds maximum limit";
        return EMBED_FATAL_TOTAL_LIMIT;
    }
    png = (uint8_t *)malloc(sizes.png_len);
    if (png == NULL) {
        free(src);
        *fatal_message = "out of memory encoding crop image";
        return EMBED_FATAL_NO_MEMORY;
    }
    png_encode_rgb(ppm.pixels, ppm.width, ppm.height, &sizes, png);
    free(src);
    src = NULL;
    uri = png_data_uri_encode(png, sizes.png_len, &sizes);
    free(png);
    png = NULL;
    if (uri == NULL) {
        *fatal_message = "out of memory encoding crop image data URI";
        return EMBED_FATAL_NO_MEMORY;
    }
    image->present = true;
    image->mime[0] = '\0';
    if (!isp_eval_html_copy_text(image->mime, sizeof(image->mime), "image/png")) {
        image->mime[0] = '\0';
    }
    image->width = ppm.width;
    image->height = ppm.height;
    image->data_uri = uri;
    image->error[0] = '\0';
    *io_total_image_bytes += sizes.uri_len;
    return EMBED_OK;
}

/* ------------------------------------------------------------------------- */
/* Public API                                                                */
/* ------------------------------------------------------------------------- */

static size_t existing_image_uri_bytes(const isp_eval_html_images *images)
{
    size_t total = 0u;
    size_t i;

    if (images == NULL || images->rois == NULL) {
        return 0u;
    }
    for (i = 0u; i < images->roi_count; ++i) {
        const isp_eval_html_image *slots[4];
        size_t k;
        slots[0] = &images->rois[i].off;
        slots[1] = &images->rois[i].on;
        slots[2] = &images->rois[i].ab;
        slots[3] = &images->rois[i].diff;
        for (k = 0u; k < 4u; ++k) {
            if (slots[k]->present && slots[k]->data_uri != NULL) {
                size_t len = strlen(slots[k]->data_uri);
                if (total > (size_t)ISP_EVAL_HTML_MAX_TOTAL_IMAGE_BYTES ||
                    len > (size_t)ISP_EVAL_HTML_MAX_TOTAL_IMAGE_BYTES - total) {
                    return (size_t)ISP_EVAL_HTML_MAX_TOTAL_IMAGE_BYTES + 1u;
                }
                total += len;
            }
        }
    }
    return total;
}

static void rollback_added_rois(isp_eval_html_images *images, size_t start_count)
{
    size_t i;

    for (i = start_count; i < images->roi_count; ++i) {
        free(images->rois[i].off.data_uri);
        free(images->rois[i].on.data_uri);
        free(images->rois[i].ab.data_uri);
        free(images->rois[i].diff.data_uri);
    }
    images->roi_count = start_count;
    if (start_count == 0u) {
        free(images->rois);
        images->rois = NULL;
    }
}

isp_eval_status isp_eval_html_load_crop_images(const char *input_dir, const isp_eval_html_report *report,
                                               isp_eval_html_images *out, isp_eval_error *err)
{
    crop_reader reader;
    size_t start_count;
    size_t total_image_bytes;
    size_t i;
    isp_eval_status status = ISP_EVAL_OK;
    const char *fatal_message = NULL;

    if (input_dir == NULL || input_dir[0] == '\0') {
        return load_fail(err, ISP_EVAL_ERR_INVALID_ARG, "input directory is null or empty");
    }
    if (report == NULL) {
        return load_fail(err, ISP_EVAL_ERR_INVALID_ARG, "report is null");
    }
    if (out == NULL) {
        return load_fail(err, ISP_EVAL_ERR_INVALID_ARG, "images output is null");
    }
    if (report->crop_count > (size_t)ISP_EVAL_HTML_MAX_CROPS ||
        out->roi_count > (size_t)ISP_EVAL_HTML_MAX_CROPS) {
        return load_fail(err, ISP_EVAL_ERR_INVALID_ARG, "crop collection count exceeds maximum");
    }
    if (out->roi_count > 0u && out->rois == NULL) {
        return load_fail(err, ISP_EVAL_ERR_INVALID_ARG, "images output is inconsistent");
    }
    if (report->crop_count > (size_t)ISP_EVAL_HTML_MAX_CROPS - out->roi_count) {
        return load_fail(err, ISP_EVAL_ERR_INVALID_ARG, "crop collection count exceeds maximum");
    }
    for (i = 0u; i < report->crop_count; ++i) {
        const char *roi = report->crops[i].roi;
        if (memchr(roi, '\0', sizeof(report->crops[i].roi)) == NULL || roi[0] == '\0' ||
            strlen(roi) > CROP_ROI_NAME_MAX) {
            return load_fail(err, ISP_EVAL_ERR_INVALID_ARG, "invalid crop ROI name in report");
        }
    }
    if (report->crop_count == 0u) {
        return ISP_EVAL_OK;
    }
    if (input_dir_is_remote_or_device(input_dir)) {
        return load_fail(err, ISP_EVAL_ERR_INVALID_ARG, "remote or device input directories are not supported");
    }
    memset(&reader, 0, sizeof(reader));
    status = crop_reader_init(&reader, input_dir, err);
    if (status != ISP_EVAL_OK) {
        return status;
    }

    start_count = out->roi_count;
    total_image_bytes = existing_image_uri_bytes(out);

    for (i = 0u; i < report->crop_count && status == ISP_EVAL_OK; ++i) {
        const isp_eval_html_crop_entry *entry = &report->crops[i];
        const char *refs[4];
        isp_eval_html_image *slots[4];
        isp_eval_html_roi_images *roi_images;
        size_t roi_len = 0u;
        bool roi_ok;
        size_t k;

        roi_ok = crop_name_valid(entry->roi, sizeof(entry->roi), &roi_len);
        roi_images = isp_eval_html_images_add_roi(out, entry->roi);
        if (roi_images == NULL) {
            status = load_fail(err, ISP_EVAL_ERR_NO_MEMORY, "out of memory allocating crop image entries");
            break;
        }
        refs[0] = entry->off_ref;
        refs[1] = entry->on_ref;
        refs[2] = entry->ab_ref;
        refs[3] = entry->diff_ref;
        slots[0] = &roi_images->off;
        slots[1] = &roi_images->on;
        slots[2] = &roi_images->ab;
        slots[3] = &roi_images->diff;

        for (k = 0u; k < CROP_KIND_COUNT; ++k) {
            char expected[96];
            size_t expected_len;
            embed_result result;

            if (!roi_ok) {
                set_image_error(slots[k], "invalid crop ROI name");
                continue;
            }
            expected_len = build_expected_ref(expected, sizeof(expected), entry->roi, roi_len, k_crop_suffixes[k]);
            if (expected_len == (size_t)-1) {
                set_image_error(slots[k], "invalid crop reference");
                continue;
            }
            if (!fixed_ref_equals(refs[k], sizeof(entry->off_ref), expected, expected_len)) {
                set_image_error(slots[k], "invalid crop reference");
                continue;
            }
            result = embed_one_crop(&reader, entry->roi, roi_len, k, &total_image_bytes, slots[k], &fatal_message);
            if (result == EMBED_FATAL_NO_MEMORY) {
                status = load_fail(err, ISP_EVAL_ERR_NO_MEMORY,
                                   fatal_message != NULL ? fatal_message : "out of memory loading crop image");
                break;
            }
            if (result == EMBED_FATAL_TOTAL_LIMIT) {
                status = load_fail(err, ISP_EVAL_ERR_UNSUPPORTED,
                                   fatal_message != NULL ? fatal_message : "total embedded image data exceeds maximum limit");
                break;
            }
        }
    }

    crop_reader_free(&reader);
    if (status != ISP_EVAL_OK) {
        rollback_added_rois(out, start_count);
    }
    return status;
}
