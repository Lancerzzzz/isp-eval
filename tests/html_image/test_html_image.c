/*
 * Unit tests for the v0.6 offline HTML report crop-image embedding stream
 * (src/html_image) and its public contract include/isp_eval/html_report.h.
 *
 * Fixtures are real temporary report directories with PPM P6 crop files.
 * Embedded images are verified independently: the test decodes the base64
 * data URI and the PNG container (signature, chunks, CRCs, zlib stored
 * blocks, Adler-32, scanline filters) without calling any production helper,
 * then compares every decoded RGB pixel with the fixture pixels.
 */
#if !defined(_WIN32) && !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif
#if !defined(_WIN32) && !defined(_DEFAULT_SOURCE)
#define _DEFAULT_SOURCE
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
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#ifndef ISP_EVAL_HTML_IMAGE_TEST_BINDIR
#define ISP_EVAL_HTML_IMAGE_TEST_BINDIR "."
#endif

static int g_checks = 0;
static int g_failures = 0;
static char g_root[1024];

#define CHECK(cond)                                                                                  \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if (!(cond)) {                                                                               \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                          \
        }                                                                                            \
    } while (0)

#define CHECK_STR_EQ(actual, expected)                                                               \
    do {                                                                                             \
        ++g_checks;                                                                                  \
        if ((actual) == NULL || (expected) == NULL || strcmp((actual), (expected)) != 0) {           \
            ++g_failures;                                                                            \
            fprintf(stderr, "FAIL %s:%d: expected [%s] got [%s]\n", __FILE__, __LINE__,              \
                    (expected) != NULL ? (expected) : "(null)",                                      \
                    (actual) != NULL ? (actual) : "(null)");                                         \
        }                                                                                            \
    } while (0)

static void setup_fail(const char *what)
{
    fprintf(stderr, "test setup error: %s (errno=%d)\n", what, errno);
    exit(2);
}

static void set_text(char *dst, size_t cap, const char *src)
{
    if (!isp_eval_html_copy_text(dst, cap, src)) {
        setup_fail("text does not fit test buffer");
    }
}

static bool contains_text(const char *haystack, const char *needle)
{
    return haystack != NULL && needle != NULL && strstr(haystack, needle) != NULL;
}

static size_t count_occurrences(const char *haystack, const char *needle)
{
    size_t count = 0u;
    size_t needle_len;
    const char *cursor;

    if (haystack == NULL || needle == NULL || needle[0] == '\0') {
        return 0u;
    }
    needle_len = strlen(needle);
    cursor = haystack;
    while ((cursor = strstr(cursor, needle)) != NULL) {
        ++count;
        cursor += needle_len;
    }
    return count;
}

/* ------------------------------------------------------------------------- */
/* Platform temp/path/link helpers                                           */
/* ------------------------------------------------------------------------- */

#ifdef _WIN32
static void to_native_path(const char *in, char *out, size_t cap)
{
    size_t i = 0u;

    while (in[i] != '\0' && i + 1u < cap) {
        out[i] = (in[i] == '/') ? '\\' : in[i];
        ++i;
    }
    out[i] = '\0';
}

static void remove_tree(const char *path)
{
    char native[2048];
    char pattern[2100];
    WIN32_FIND_DATAA fd;
    HANDLE h;

    to_native_path(path, native, sizeof(native));
    if (snprintf(pattern, sizeof(pattern), "%s\\*", native) < 0) {
        return;
    }
    h = FindFirstFileA(pattern, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            char child[4096];
            if (strcmp(fd.cFileName, ".") == 0 || strcmp(fd.cFileName, "..") == 0) {
                continue;
            }
            if (snprintf(child, sizeof(child), "%s\\%s", native, fd.cFileName) < 0) {
                continue;
            }
            if ((fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0u) {
                if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0u) {
                    RemoveDirectoryA(child);
                } else {
                    remove_tree(child);
                }
            } else if ((fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0u) {
                DeleteFileA(child);
            } else {
                SetFileAttributesA(child, FILE_ATTRIBUTE_NORMAL);
                remove(child);
            }
        } while (FindNextFileA(h, &fd) != 0);
        FindClose(h);
    }
    RemoveDirectoryA(native);
    DeleteFileA(native);
}

static void make_dir(const char *path)
{
    if (_mkdir(path) != 0 && errno != EEXIST) {
        setup_fail("cannot create test directory");
    }
}

static bool make_dir_link(const char *link_path, const char *target_path)
{
    char link_native[2048];
    char target_native[2048];
    char command[4300];

    to_native_path(link_path, link_native, sizeof(link_native));
    to_native_path(target_path, target_native, sizeof(target_native));
    if (snprintf(command, sizeof(command), "mklink /J \"%s\" \"%s\" >nul 2>nul", link_native,
                 target_native) < 0) {
        return false;
    }
    return system(command) == 0;
}

static bool make_file_link(const char *link_path, const char *target_path)
{
    char link_native[2048];
    char target_native[2048];
    char command[4300];

    to_native_path(link_path, link_native, sizeof(link_native));
    to_native_path(target_path, target_native, sizeof(target_native));
    if (snprintf(command, sizeof(command), "mklink \"%s\" \"%s\" >nul 2>nul", link_native,
                 target_native) < 0) {
        return false;
    }
    return system(command) == 0;
}
#else
static void remove_tree(const char *path)
{
    struct stat st;
    DIR *dir;
    struct dirent *entry;

    if (lstat(path, &st) != 0) {
        return;
    }
    if (S_ISLNK(st.st_mode) || !S_ISDIR(st.st_mode)) {
        unlink(path);
        return;
    }
    dir = opendir(path);
    if (dir == NULL) {
        rmdir(path);
        return;
    }
    while ((entry = readdir(dir)) != NULL) {
        char child[4096];
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        if (snprintf(child, sizeof(child), "%s/%s", path, entry->d_name) < 0) {
            continue;
        }
        remove_tree(child);
    }
    closedir(dir);
    rmdir(path);
}

static void make_dir(const char *path)
{
    if (mkdir(path, 0777) != 0 && errno != EEXIST) {
        setup_fail("cannot create test directory");
    }
}

static bool make_dir_link(const char *link_path, const char *target_path)
{
    return symlink(target_path, link_path) == 0;
}

static bool make_file_link(const char *link_path, const char *target_path)
{
    return symlink(target_path, link_path) == 0;
}
#endif

static void path_join(char *dst, size_t cap, const char *a, const char *b)
{
    int written = snprintf(dst, cap, "%s/%s", a, b);
    if (written < 0 || (size_t)written >= cap) {
        setup_fail("test path too long");
    }
}

static void prepare_topic(const char *topic)
{
    char parent[1024];
    int written;

    written = snprintf(parent, sizeof(parent), "%s/html_image_tmp", ISP_EVAL_HTML_IMAGE_TEST_BINDIR);
    if (written < 0 || (size_t)written >= sizeof(parent)) {
        setup_fail("bindir too long");
    }
    make_dir(parent);
    written = snprintf(g_root, sizeof(g_root), "%s/%s", parent, topic);
    if (written < 0 || (size_t)written >= sizeof(g_root)) {
        setup_fail("topic path too long");
    }
    remove_tree(g_root);
    make_dir(g_root);
}

static void cleanup_topic(void)
{
    remove_tree(g_root);
}

static void remove_file(const char *path)
{
    (void)remove(path);
}

/* ------------------------------------------------------------------------- */
/* PPM/report fixture helpers                                                */
/* ------------------------------------------------------------------------- */

static void write_raw_file(const char *path, const void *data, size_t len)
{
    FILE *f = fopen(path, "wb");

    if (f == NULL) {
        setup_fail("cannot create fixture file");
    }
    if (len > 0u && fwrite(data, 1u, len, f) != len) {
        fclose(f);
        setup_fail("cannot write fixture file");
    }
    if (fclose(f) != 0) {
        setup_fail("cannot close fixture file");
    }
}

static void write_ppm(const char *path, uint32_t width, uint32_t height, const uint8_t *rgb)
{
    char header[64];
    int header_len;
    size_t pixel_bytes = (size_t)width * (size_t)height * 3u;
    FILE *f;

    header_len = snprintf(header, sizeof(header), "P6\n%u %u\n255\n", (unsigned)width, (unsigned)height);
    if (header_len < 0 || (size_t)header_len >= sizeof(header)) {
        setup_fail("PPM header too long");
    }
    f = fopen(path, "wb");
    if (f == NULL) {
        setup_fail("cannot create PPM fixture");
    }
    if (fwrite(header, 1u, (size_t)header_len, f) != (size_t)header_len) {
        fclose(f);
        setup_fail("cannot write PPM header");
    }
    if (pixel_bytes > 0u && fwrite(rgb, 1u, pixel_bytes, f) != pixel_bytes) {
        fclose(f);
        setup_fail("cannot write PPM payload");
    }
    if (fclose(f) != 0) {
        setup_fail("cannot close PPM fixture");
    }
}

static void write_ppm_zeros(const char *path, uint32_t width, uint32_t height)
{
    static const uint8_t zeros[4096] = {0};
    char header[64];
    int header_len;
    size_t remaining = (size_t)width * (size_t)height * 3u;
    FILE *f;

    header_len = snprintf(header, sizeof(header), "P6\n%u %u\n255\n", (unsigned)width, (unsigned)height);
    if (header_len < 0 || (size_t)header_len >= sizeof(header)) {
        setup_fail("PPM header too long");
    }
    f = fopen(path, "wb");
    if (f == NULL) {
        setup_fail("cannot create PPM fixture");
    }
    if (fwrite(header, 1u, (size_t)header_len, f) != (size_t)header_len) {
        fclose(f);
        setup_fail("cannot write PPM header");
    }
    while (remaining > 0u) {
        size_t chunk = remaining > sizeof(zeros) ? sizeof(zeros) : remaining;
        if (fwrite(zeros, 1u, chunk, f) != chunk) {
            fclose(f);
            setup_fail("cannot write PPM payload");
        }
        remaining -= chunk;
    }
    if (fclose(f) != 0) {
        setup_fail("cannot close PPM fixture");
    }
}

static void write_zeros_file(const char *path, size_t size)
{
    static const uint8_t zeros[4096] = {0};
    size_t remaining = size;
    FILE *f = fopen(path, "wb");

    if (f == NULL) {
        setup_fail("cannot create large fixture");
    }
    while (remaining > 0u) {
        size_t chunk = remaining > sizeof(zeros) ? sizeof(zeros) : remaining;
        if (fwrite(zeros, 1u, chunk, f) != chunk) {
            fclose(f);
            setup_fail("cannot write large fixture");
        }
        remaining -= chunk;
    }
    if (fclose(f) != 0) {
        setup_fail("cannot close large fixture");
    }
}

static uint8_t *make_expected_ab(uint32_t width, uint32_t height, const uint8_t *off, const uint8_t *on,
                                 size_t *out_len)
{
    size_t row_bytes = (size_t)width * 3u;
    size_t ab_width = (size_t)width * 2u + 4u;
    size_t ab_row = ab_width * 3u;
    uint8_t *ab = (uint8_t *)malloc(ab_row * (size_t)height);
    uint32_t y;
    size_t i;

    if (ab == NULL) {
        setup_fail("out of memory building AB fixture");
    }
    for (y = 0u; y < height; ++y) {
        const uint8_t *off_row = off + (size_t)y * row_bytes;
        const uint8_t *on_row = on + (size_t)y * row_bytes;
        uint8_t *row = ab + (size_t)y * ab_row;
        memcpy(row, off_row, row_bytes);
        for (i = 0u; i < 4u; ++i) {
            row[row_bytes + i * 3u] = 128u;
            row[row_bytes + i * 3u + 1u] = 128u;
            row[row_bytes + i * 3u + 2u] = 128u;
        }
        memcpy(row + row_bytes + 12u, on_row, row_bytes);
    }
    *out_len = ab_row * (size_t)height;
    return ab;
}

static uint8_t *make_expected_diff(uint32_t width, uint32_t height, const uint8_t *off, const uint8_t *on,
                                   size_t *out_len)
{
    size_t len = (size_t)width * (size_t)height * 3u;
    uint8_t *diff = (uint8_t *)malloc(len);
    size_t i;

    if (diff == NULL) {
        setup_fail("out of memory building diff fixture");
    }
    for (i = 0u; i < len; ++i) {
        diff[i] = off[i] >= on[i] ? (uint8_t)(off[i] - on[i]) : (uint8_t)(on[i] - off[i]);
    }
    *out_len = len;
    return diff;
}

static void crop_path(char *dst, size_t cap, const char *dir, const char *roi, const char *suffix)
{
    int written = snprintf(dst, cap, "%s/%s_%s.ppm", dir, roi, suffix);
    if (written < 0 || (size_t)written >= cap) {
        setup_fail("crop fixture path too long");
    }
}

static void write_roi_set(const char *dir, const char *roi, uint32_t width, uint32_t height, const uint8_t *off,
                          const uint8_t *on)
{
    char path[1024];
    uint8_t *ab;
    uint8_t *diff;
    size_t ab_len = 0u;
    size_t diff_len = 0u;

    ab = make_expected_ab(width, height, off, on, &ab_len);
    diff = make_expected_diff(width, height, off, on, &diff_len);
    crop_path(path, sizeof(path), dir, roi, "off");
    write_ppm(path, width, height, off);
    crop_path(path, sizeof(path), dir, roi, "on");
    write_ppm(path, width, height, on);
    crop_path(path, sizeof(path), dir, roi, "ab");
    write_ppm(path, (uint32_t)((size_t)width * 2u + 4u), height, ab);
    crop_path(path, sizeof(path), dir, roi, "diff");
    write_ppm(path, width, height, diff);
    free(ab);
    free(diff);
}

static void build_ref(char *dst, size_t cap, const char *roi, const char *suffix)
{
    int written = snprintf(dst, cap, "crops/%s_%s.ppm", roi, suffix);
    if (written < 0 || (size_t)written >= cap) {
        setup_fail("crop ref too long");
    }
}

static isp_eval_html_crop_entry *add_valid_crop(isp_eval_html_report *report, const char *roi)
{
    isp_eval_html_crop_entry *entry = isp_eval_html_report_add_crop(report, roi);
    char ref[ISP_EVAL_HTML_REF_MAX];

    if (entry == NULL) {
        setup_fail("cannot add crop to test report");
    }
    build_ref(ref, sizeof(ref), roi, "off");
    set_text(entry->off_ref, sizeof(entry->off_ref), ref);
    build_ref(ref, sizeof(ref), roi, "on");
    set_text(entry->on_ref, sizeof(entry->on_ref), ref);
    build_ref(ref, sizeof(ref), roi, "ab");
    set_text(entry->ab_ref, sizeof(entry->ab_ref), ref);
    build_ref(ref, sizeof(ref), roi, "diff");
    set_text(entry->diff_ref, sizeof(entry->diff_ref), ref);
    return entry;
}

static void init_report(isp_eval_html_report *report, isp_eval_html_report_kind kind)
{
    isp_eval_html_metric *metric;

    isp_eval_html_report_init(report);
    report->kind = kind;
    set_text(report->case_id, sizeof(report->case_id), "test_case");
    set_text(report->module, sizeof(report->module), "color_transform");
    set_text(report->scene, sizeof(report->scene), "test_scene");
    set_text(report->provenance, sizeof(report->provenance), "synthetic_selfcheck");
    set_text(report->data_note, sizeof(report->data_note), "note");
    set_text(report->switch_confirmed, sizeof(report->switch_confirmed), "yes");
    set_text(report->evaluator_version, sizeof(report->evaluator_version), "isp-eval 0.5.0");
    set_text(report->contract_version, sizeof(report->contract_version), "1");
    set_text(report->verdict, sizeof(report->verdict), "improved");
    set_text(report->verdict_reason, sizeof(report->verdict_reason), "target_improved");
    set_text(report->side_effect, sizeof(report->side_effect), "clean");
    set_text(report->side_effect_note, sizeof(report->side_effect_note), "guard_clean");
    set_text(report->crop_frame_offset, sizeof(report->crop_frame_offset), "0");
    metric = isp_eval_html_report_add_metric(report);
    if (metric != NULL) {
        set_text(metric->id, sizeof(metric->id), "m");
        set_text(metric->label, sizeof(metric->label), "Metric");
        set_text(metric->role, sizeof(metric->role), "target");
        set_text(metric->direction, sizeof(metric->direction), "lower_is_better");
        set_text(metric->unit, sizeof(metric->unit), "code8");
        metric->valid = true;
        set_text(metric->a_value, sizeof(metric->a_value), "2");
        set_text(metric->b_value, sizeof(metric->b_value), "1");
        set_text(metric->delta, sizeof(metric->delta), "-1");
    }
}

static void fill_pattern(uint8_t *rgb, uint32_t width, uint32_t height, unsigned seed)
{
    uint32_t x;
    uint32_t y;
    size_t i = 0u;

    for (y = 0u; y < height; ++y) {
        for (x = 0u; x < width; ++x) {
            rgb[i++] = (uint8_t)((x * 37u + y * 53u + seed * 11u) & 255u);
            rgb[i++] = (uint8_t)((x * 17u + y * 71u + seed * 29u + 5u) & 255u);
            rgb[i++] = (uint8_t)((x * 91u + y * 13u + seed * 7u + 200u) & 255u);
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Independent base64 / PNG decoder used to verify actual pixels             */
/* ------------------------------------------------------------------------- */

static uint32_t rd_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint32_t crc32_ref(const uint8_t *data, size_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    size_t i;

    for (i = 0u; i < len; ++i) {
        unsigned int bit;
        crc ^= (uint32_t)data[i];
        for (bit = 0u; bit < 8u; ++bit) {
            if ((crc & 1u) != 0u) {
                crc = (crc >> 1) ^ 0xEDB88320u;
            } else {
                crc >>= 1;
            }
        }
    }
    return ~crc;
}

static uint32_t adler32_ref(const uint8_t *data, size_t len)
{
    uint32_t s1 = 1u;
    uint32_t s2 = 0u;
    size_t i;

    for (i = 0u; i < len; ++i) {
        s1 = (s1 + (uint32_t)data[i]) % 65521u;
        s2 = (s2 + s1) % 65521u;
    }
    return (s2 << 16) | s1;
}

static int b64_value(char c)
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

static bool b64_decode_alloc(const char *src, size_t len, uint8_t **out, size_t *out_len)
{
    uint8_t *buf;
    size_t cap;
    size_t pos = 0u;
    size_t i;

    *out = NULL;
    *out_len = 0u;
    if (src == NULL || len == 0u || (len % 4u) != 0u) {
        return false;
    }
    cap = (len / 4u) * 3u;
    buf = (uint8_t *)malloc(cap > 0u ? cap : 1u);
    if (buf == NULL) {
        return false;
    }
    for (i = 0u; i < len; i += 4u) {
        bool last = (i + 4u == len);
        bool pad2 = src[i + 2u] == '=';
        bool pad1 = src[i + 3u] == '=';
        int a = b64_value(src[i]);
        int b = b64_value(src[i + 1u]);
        int c;
        int d;

        if (a < 0 || b < 0) {
            free(buf);
            return false;
        }
        if (pad2) {
            if (!last || !pad1) {
                free(buf);
                return false;
            }
            buf[pos++] = (uint8_t)((a << 2) | (b >> 4));
            continue;
        }
        c = b64_value(src[i + 2u]);
        if (c < 0) {
            free(buf);
            return false;
        }
        if (pad1) {
            if (!last) {
                free(buf);
                return false;
            }
            buf[pos++] = (uint8_t)((a << 2) | (b >> 4));
            buf[pos++] = (uint8_t)((b << 4) | (c >> 2));
            continue;
        }
        d = b64_value(src[i + 3u]);
        if (d < 0) {
            free(buf);
            return false;
        }
        buf[pos++] = (uint8_t)((a << 2) | (b >> 4));
        buf[pos++] = (uint8_t)((b << 4) | (c >> 2));
        buf[pos++] = (uint8_t)((c << 6) | d);
    }
    *out = buf;
    *out_len = pos;
    return true;
}

typedef struct decoded_png {
    uint32_t width;
    uint32_t height;
    uint8_t *pixels;
    size_t pixels_len;
} decoded_png;

static bool decode_png_image(const isp_eval_html_image *image, decoded_png *out)
{
    static const uint8_t k_signature[8] = {0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au};
    static const char k_prefix[] = "data:image/png;base64,";
    const size_t prefix_len = sizeof(k_prefix) - 1u;
    uint8_t *png = NULL;
    size_t png_len = 0u;
    size_t pos = 8u;
    bool have_ihdr = false;
    bool have_iend = false;
    uint32_t width = 0u;
    uint32_t height = 0u;
    uint8_t *idat = NULL;
    size_t idat_len = 0u;
    size_t idat_cap = 0u;
    uint8_t *raw = NULL;
    size_t raw_len = 0u;
    size_t raw_cap = 0u;
    uint8_t *pixels = NULL;
    bool ok = false;
    size_t uri_len;

    memset(out, 0, sizeof(*out));
    if (image == NULL || !image->present) {
        return false;
    }
    if (image->width == 0u || image->height == 0u ||
        image->width > (uint32_t)ISP_EVAL_HTML_MAX_IMAGE_DIMENSION ||
        image->height > (uint32_t)ISP_EVAL_HTML_MAX_IMAGE_DIMENSION ||
        (uint64_t)image->width * (uint64_t)image->height > (uint64_t)ISP_EVAL_HTML_MAX_IMAGE_PIXELS) {
        return false;
    }
    if (strcmp(image->mime, "image/png") != 0 || image->data_uri == NULL) {
        return false;
    }
    uri_len = strlen(image->data_uri);
    if (uri_len <= prefix_len || uri_len > (size_t)ISP_EVAL_HTML_MAX_IMAGE_DATA_URI_BYTES ||
        memcmp(image->data_uri, k_prefix, prefix_len) != 0) {
        return false;
    }
    if (!b64_decode_alloc(image->data_uri + prefix_len, uri_len - prefix_len, &png, &png_len)) {
        return false;
    }
    if (png_len < 8u + 25u + 12u + 12u || memcmp(png, k_signature, 8u) != 0) {
        goto done;
    }
    while (pos < png_len) {
        uint32_t len;
        const uint8_t *type;
        const uint8_t *data;
        uint32_t stored_crc;

        if (png_len - pos < 12u) {
            goto done;
        }
        len = rd_be32(png + pos);
        if ((size_t)len > png_len - pos - 12u) {
            goto done;
        }
        type = png + pos + 4u;
        data = png + pos + 8u;
        stored_crc = rd_be32(data + (size_t)len);
        if (crc32_ref(type, 4u + (size_t)len) != stored_crc) {
            goto done;
        }
        if (memcmp(type, "IHDR", 4u) == 0) {
            if (have_ihdr || pos != 8u || len != 13u) {
                goto done;
            }
            width = rd_be32(data);
            height = rd_be32(data + 4u);
            if (data[8] != 8u || data[9] != 2u || data[10] != 0u || data[11] != 0u || data[12] != 0u) {
                goto done;
            }
            if (width == 0u || height == 0u || width != image->width || height != image->height) {
                goto done;
            }
            have_ihdr = true;
        } else if (memcmp(type, "IDAT", 4u) == 0) {
            size_t grown_cap;
            uint8_t *grown;
            if (!have_ihdr) {
                goto done;
            }
            if (len > 0u) {
                if (idat_len > ((size_t)-1) - (size_t)len) {
                    goto done;
                }
                grown_cap = idat_len + (size_t)len;
                if (grown_cap > idat_cap) {
                    grown = (uint8_t *)realloc(idat, grown_cap);
                    if (grown == NULL) {
                        goto done;
                    }
                    idat = grown;
                    idat_cap = grown_cap;
                }
                memcpy(idat + idat_len, data, (size_t)len);
                idat_len += (size_t)len;
            }
        } else if (memcmp(type, "IEND", 4u) == 0) {
            if (!have_ihdr || len != 0u) {
                goto done;
            }
            have_iend = true;
            pos += 12u + (size_t)len;
            break;
        } else {
            goto done;
        }
        pos += 12u + (size_t)len;
    }
    if (!have_ihdr || !have_iend || pos != png_len || idat == NULL || idat_len < 6u) {
        goto done;
    }
    {
        uint8_t cmf = idat[0];
        uint8_t flg = idat[1];
        size_t z = 2u;
        bool final = false;
        size_t row_bytes = (size_t)width * 3u;
        size_t row_stride = row_bytes + 1u;
        uint32_t expected_adler;
        uint32_t y;

        if ((cmf & 0x0Fu) != 8u || (((uint32_t)cmf << 8) | (uint32_t)flg) % 31u != 0u ||
            (flg & 0x20u) != 0u) {
            goto done;
        }
        while (!final) {
            uint8_t header;
            uint16_t block_len;
            uint16_t nlen;
            size_t new_cap;
            uint8_t *grown;

            if (z + 5u > idat_len - 4u) {
                goto done;
            }
            header = idat[z++];
            final = (header & 1u) != 0u;
            if (((header >> 1) & 3u) != 0u || (header & 0xF8u) != 0u) {
                goto done;
            }
            block_len = (uint16_t)((uint16_t)idat[z] | ((uint16_t)idat[z + 1u] << 8));
            nlen = (uint16_t)((uint16_t)idat[z + 2u] | ((uint16_t)idat[z + 3u] << 8));
            z += 4u;
            if ((uint32_t)(0xFFFFu - (uint32_t)block_len) != (uint32_t)nlen) {
                goto done;
            }
            if ((size_t)block_len > idat_len - 4u - z) {
                goto done;
            }
            if ((size_t)block_len > 0u) {
                if (raw_len > ((size_t)-1) - (size_t)block_len) {
                    goto done;
                }
                new_cap = raw_len + (size_t)block_len;
                if (new_cap > raw_cap) {
                    grown = (uint8_t *)realloc(raw, new_cap);
                    if (grown == NULL) {
                        goto done;
                    }
                    raw = grown;
                    raw_cap = new_cap;
                }
                memcpy(raw + raw_len, idat + z, (size_t)block_len);
                raw_len += (size_t)block_len;
            }
            z += (size_t)block_len;
        }
        if (z + 4u != idat_len) {
            goto done;
        }
        expected_adler = rd_be32(idat + z);
        if (raw_len != row_stride * (size_t)height || adler32_ref(raw, raw_len) != expected_adler) {
            goto done;
        }
        pixels = (uint8_t *)malloc(row_bytes * (size_t)height);
        if (pixels == NULL) {
            goto done;
        }
        for (y = 0u; y < height; ++y) {
            const uint8_t *row_in = raw + (size_t)y * row_stride;
            if (row_in[0] != 0u) {
                goto done;
            }
            memcpy(pixels + (size_t)y * row_bytes, row_in + 1u, row_bytes);
        }
        out->width = width;
        out->height = height;
        out->pixels = pixels;
        out->pixels_len = row_bytes * (size_t)height;
        pixels = NULL;
        ok = true;
    }

done:
    free(pixels);
    free(raw);
    free(idat);
    free(png);
    if (!ok) {
        memset(out, 0, sizeof(*out));
    }
    return ok;
}

static bool image_decodes_to(const isp_eval_html_image *image, uint32_t width, uint32_t height, const uint8_t *rgb)
{
    decoded_png decoded;
    size_t expected_len = (size_t)width * (size_t)height * 3u;
    bool ok;

    if (!decode_png_image(image, &decoded)) {
        return false;
    }
    ok = decoded.width == width && decoded.height == height && decoded.pixels_len == expected_len &&
         memcmp(decoded.pixels, rgb, expected_len) == 0;
    free(decoded.pixels);
    return ok;
}

/* ------------------------------------------------------------------------- */
/* Topic: pixels (small sizes, odd widths, four-corner colors, AB/diff)       */
/* ------------------------------------------------------------------------- */

static const uint8_t k_corner_off[12] = {
    255u, 0u,   0u,   0u,   255u, 0u,
    0u,   0u,   255u, 255u, 255u, 255u,
};
static const uint8_t k_corner_on[12] = {
    1u,   2u,   3u,   4u,   5u,   6u,
    250u, 251u, 252u, 0u,   0u,   0u,
};
static const uint8_t k_tiny_off[3] = {0x12u, 0x34u, 0x56u};
static const uint8_t k_tiny_on[3] = {0xFEu, 0x00u, 0xA5u};

static void test_pixels(void)
{
    char crops_dir[1024];
    isp_eval_html_report report;
    isp_eval_html_images images;
    isp_eval_error err;
    const uint8_t *off_arrays[3];
    const uint8_t *on_arrays[3];
    uint32_t widths[3] = {2u, 1u, 5u};
    uint32_t heights[3] = {2u, 1u, 3u};
    uint8_t odd_off[5u * 3u * 3u];
    uint8_t odd_on[5u * 3u * 3u];
    const char *rois[3] = {"corner", "tiny", "odd_5x3"};
    uint8_t *ab_expected[3];
    uint8_t *diff_expected[3];
    size_t ab_lens[3];
    size_t diff_lens[3];
    isp_eval_status status;
    size_t i;

    prepare_topic("pixels");
    path_join(crops_dir, sizeof(crops_dir), g_root, "crops");
    make_dir(crops_dir);

    fill_pattern(odd_off, 5u, 3u, 1u);
    fill_pattern(odd_on, 5u, 3u, 2u);
    off_arrays[0] = k_corner_off;
    on_arrays[0] = k_corner_on;
    off_arrays[1] = k_tiny_off;
    on_arrays[1] = k_tiny_on;
    off_arrays[2] = odd_off;
    on_arrays[2] = odd_on;

    init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
    for (i = 0u; i < 3u; ++i) {
        (void)add_valid_crop(&report, rois[i]);
        write_roi_set(crops_dir, rois[i], widths[i], heights[i], off_arrays[i], on_arrays[i]);
        ab_expected[i] =
            make_expected_ab(widths[i], heights[i], off_arrays[i], on_arrays[i], &ab_lens[i]);
        diff_expected[i] =
            make_expected_diff(widths[i], heights[i], off_arrays[i], on_arrays[i], &diff_lens[i]);
    }

    isp_eval_html_images_init(&images);
    isp_eval_error_clear(&err);
    status = isp_eval_html_load_crop_images(g_root, &report, &images, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(images.roi_count == 3u);
    if (images.roi_count == 3u) {
        for (i = 0u; i < 3u; ++i) {
            const isp_eval_html_roi_images *roi = &images.rois[i];
            CHECK_STR_EQ(roi->roi, rois[i]);
            CHECK(roi->off.present);
            CHECK(roi->on.present);
            CHECK(roi->ab.present);
            CHECK(roi->diff.present);
            CHECK(roi->off.width == widths[i] && roi->off.height == heights[i]);
            CHECK(roi->on.width == widths[i] && roi->on.height == heights[i]);
            CHECK(roi->diff.width == widths[i] && roi->diff.height == heights[i]);
            CHECK(roi->ab.width == widths[i] * 2u + 4u && roi->ab.height == heights[i]);
            CHECK(image_decodes_to(&roi->off, widths[i], heights[i], off_arrays[i]));
            CHECK(image_decodes_to(&roi->on, widths[i], heights[i], on_arrays[i]));
            CHECK(image_decodes_to(&roi->ab, widths[i] * 2u + 4u, heights[i], ab_expected[i]));
            CHECK(image_decodes_to(&roi->diff, widths[i], heights[i], diff_expected[i]));
        }

        /* Explicit four-corner orientation check on the 2x2 OFF image. */
        {
            decoded_png decoded;
            CHECK(decode_png_image(&images.rois[0].off, &decoded));
            if (decoded.pixels != NULL) {
                CHECK(decoded.pixels[0] == 255u && decoded.pixels[1] == 0u && decoded.pixels[2] == 0u);
                CHECK(decoded.pixels[3] == 0u && decoded.pixels[4] == 255u && decoded.pixels[5] == 0u);
                CHECK(decoded.pixels[6] == 0u && decoded.pixels[7] == 0u && decoded.pixels[8] == 255u);
                CHECK(decoded.pixels[9] == 255u && decoded.pixels[10] == 255u && decoded.pixels[11] == 255u);
                free(decoded.pixels);
            }
        }
        /* Tiny 1x1 AB must keep the 4-pixel grey bar and exact neighbors. */
        {
            decoded_png decoded;
            CHECK(decode_png_image(&images.rois[1].ab, &decoded));
            if (decoded.pixels != NULL) {
                uint32_t col;
                CHECK(decoded.width == 6u && decoded.height == 1u);
                for (col = 1u; col <= 4u; ++col) {
                    CHECK(decoded.pixels[(size_t)col * 3u] == 128u);
                    CHECK(decoded.pixels[(size_t)col * 3u + 1u] == 128u);
                    CHECK(decoded.pixels[(size_t)col * 3u + 2u] == 128u);
                }
                CHECK(decoded.pixels[0] == 0x12u && decoded.pixels[1] == 0x34u && decoded.pixels[2] == 0x56u);
                CHECK(decoded.pixels[15] == 0xFEu && decoded.pixels[16] == 0x00u && decoded.pixels[17] == 0xA5u);
                free(decoded.pixels);
            }
        }
        /* Odd 5x3 corners verify row order (top-left origin, no row shift). */
        {
            decoded_png decoded;
            CHECK(decode_png_image(&images.rois[2].off, &decoded));
            if (decoded.pixels != NULL) {
                CHECK(decoded.width == 5u && decoded.height == 3u);
                CHECK(memcmp(decoded.pixels, odd_off, sizeof(odd_off)) == 0);
                CHECK(decoded.pixels[0] == odd_off[0] && decoded.pixels[1] == odd_off[1] &&
                      decoded.pixels[2] == odd_off[2]);
                CHECK(decoded.pixels[12] == odd_off[12] && decoded.pixels[13] == odd_off[13] &&
                      decoded.pixels[14] == odd_off[14]);
                CHECK(decoded.pixels[30] == odd_off[30] && decoded.pixels[31] == odd_off[31] &&
                      decoded.pixels[32] == odd_off[32]);
                CHECK(decoded.pixels[42] == odd_off[42] && decoded.pixels[43] == odd_off[43] &&
                      decoded.pixels[44] == odd_off[44]);
                free(decoded.pixels);
            }
        }
    }

    /* Renderer integration: valid embedded data URIs become <img> elements. */
    {
        char *html = NULL;
        size_t html_len = 0u;
        isp_eval_error_clear(&err);
        CHECK(isp_eval_html_render(&report, &images, &html, &html_len, &err) == ISP_EVAL_OK);
        if (html != NULL) {
            CHECK(strlen(html) == html_len);
            CHECK(count_occurrences(html, "<img src=\"data:image/png;base64,") == 12u);
            CHECK(!contains_text(html, "该图不可用："));
            CHECK(contains_text(html, "width=\"14\" height=\"3\""));
            CHECK(!contains_text(html, g_root));
            isp_eval_html_free(html);
        }
    }

    isp_eval_html_images_free(&images);
    isp_eval_html_report_free(&report);
    for (i = 0u; i < 3u; ++i) {
        free(ab_expected[i]);
        free(diff_expected[i]);
    }
    cleanup_topic();
}

/* ------------------------------------------------------------------------- */
/* Topic: boundaries (leading whitespace bytes, header whitespace, limits)   */
/* ------------------------------------------------------------------------- */

static void test_boundaries(void)
{
    char crops_dir[1024];
    char path[1024];
    isp_eval_html_report report;
    isp_eval_html_images images;
    isp_eval_error err;
    isp_eval_status status;
    static const uint8_t ws_pixels[12] = {0x0Au, 0x20u, 0x09u, 0x0Du, 0x0Cu, 0x0Bu,
                                          0x00u, 0xFFu, 0x80u, 0x7Fu, 0xFEu, 0x01u};
    static const uint8_t ws_on_pixels[12] = {0x01u, 0xFEu, 0x7Fu, 0x80u, 0xFFu, 0x00u,
                                             0x0Bu, 0x0Cu, 0x0Du, 0x09u, 0x20u, 0x0Au};
    static const uint8_t ws2_pixels[6] = {0x0Du, 0x0Au, 0x09u, 0x20u, 0x00u, 0xFFu};
    static const uint8_t space_pixels[3] = {0x20u, 0x0Au, 0x0Du};
    static const char spacer_header[] = "P6\n1 1\n255 ";
    static const char crlf_header[] = "P6\r\n2 1\n255\t";
    uint8_t *big_pixels;
    uint8_t *big_on;
    uint8_t *block_pixels;
    uint8_t *block_on;
    size_t i;

    prepare_topic("boundaries");
    path_join(crops_dir, sizeof(crops_dir), g_root, "crops");
    make_dir(crops_dir);

    init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);

    /* Leading payload byte is '\n' (0x0A) and other whitespace/NUL bytes follow. */
    add_valid_crop(&report, "ws_newline");
    write_roi_set(crops_dir, "ws_newline", 4u, 1u, ws_pixels, ws_on_pixels);
    /* Header separator after maxval is a single space; first payload byte is ' '. */
    add_valid_crop(&report, "ws_space_header");
    write_roi_set(crops_dir, "ws_space_header", 1u, 1u, space_pixels, k_tiny_on);
    crop_path(path, sizeof(path), crops_dir, "ws_space_header", "off");
    {
        uint8_t raw[sizeof(spacer_header) - 1u + sizeof(space_pixels)];
        memcpy(raw, spacer_header, sizeof(spacer_header) - 1u);
        memcpy(raw + sizeof(spacer_header) - 1u, space_pixels, sizeof(space_pixels));
        write_raw_file(path, raw, sizeof(raw));
    }
    /* CRLF between header tokens, tab after maxval, first payload byte CR. */
    add_valid_crop(&report, "ws_crlf_header");
    write_roi_set(crops_dir, "ws_crlf_header", 2u, 1u, ws2_pixels, ws_pixels);
    crop_path(path, sizeof(path), crops_dir, "ws_crlf_header", "off");
    {
        uint8_t raw[sizeof(crlf_header) - 1u + sizeof(ws2_pixels)];
        memcpy(raw, crlf_header, sizeof(crlf_header) - 1u);
        memcpy(raw + sizeof(crlf_header) - 1u, ws2_pixels, sizeof(ws2_pixels));
        write_raw_file(path, raw, sizeof(raw));
    }

    /* Maximum height (16384) exercises multi-block stored deflate and a block
     * boundary that falls inside a scanline (raw_len = 65536 = 65535 + 1). */
    big_pixels = (uint8_t *)malloc(1u * 16384u * 3u);
    big_on = (uint8_t *)malloc(1u * 16384u * 3u);
    if (big_pixels == NULL || big_on == NULL) {
        setup_fail("out of memory building max-height fixture");
    }
    for (i = 0u; i < 16384u; ++i) {
        big_pixels[i * 3u] = (uint8_t)(i & 255u);
        big_pixels[i * 3u + 1u] = (uint8_t)((i >> 8) & 255u);
        big_pixels[i * 3u + 2u] = (uint8_t)((i * 7u + 3u) & 255u);
        big_on[i * 3u] = (uint8_t)((i * 3u) & 255u);
        big_on[i * 3u + 1u] = (uint8_t)(255u - (i & 255u));
        big_on[i * 3u + 2u] = (uint8_t)(i & 127u);
    }
    add_valid_crop(&report, "max_height");
    write_roi_set(crops_dir, "max_height", 1u, 16384u, big_pixels, big_on);
    free(big_pixels);
    free(big_on);

    /* Odd width multi-block payload (73x301: raw_len 66220 > 65535, stride
     * 220 does not divide the 65535 block boundary, so a stored block ends
     * in the middle of a scanline). */
    block_pixels = (uint8_t *)malloc(73u * 301u * 3u);
    block_on = (uint8_t *)malloc(73u * 301u * 3u);
    if (block_pixels == NULL || block_on == NULL) {
        setup_fail("out of memory building multiblock fixture");
    }
    fill_pattern(block_pixels, 73u, 301u, 5u);
    fill_pattern(block_on, 73u, 301u, 6u);
    add_valid_crop(&report, "odd_multiblock");
    write_roi_set(crops_dir, "odd_multiblock", 73u, 301u, block_pixels, block_on);

    /* AB width at the dimension limit: ROI width 8190 -> AB width 16384. */
    {
        uint8_t off_wide[8190u * 3u];
        uint8_t on_wide[8190u * 3u];
        fill_pattern(off_wide, 8190u, 1u, 3u);
        fill_pattern(on_wide, 8190u, 1u, 4u);
        add_valid_crop(&report, "ab_max_width");
        write_roi_set(crops_dir, "ab_max_width", 8190u, 1u, off_wide, on_wide);
    }

    isp_eval_html_images_init(&images);
    isp_eval_error_clear(&err);
    status = isp_eval_html_load_crop_images(g_root, &report, &images, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(images.roi_count == 6u);
    if (images.roi_count == 6u) {
        CHECK(image_decodes_to(&images.rois[0].off, 4u, 1u, ws_pixels));
        CHECK(image_decodes_to(&images.rois[1].off, 1u, 1u, space_pixels));
        CHECK(image_decodes_to(&images.rois[2].off, 2u, 1u, ws2_pixels));
        CHECK(images.rois[3].off.present && images.rois[3].off.width == 1u && images.rois[3].off.height == 16384u);
        CHECK(images.rois[3].ab.present && images.rois[3].ab.width == 6u && images.rois[3].ab.height == 16384u);
        CHECK(images.rois[3].diff.present && images.rois[3].diff.width == 1u && images.rois[3].diff.height == 16384u);
        CHECK(images.rois[4].off.present && images.rois[4].off.width == 73u && images.rois[4].off.height == 301u);
        CHECK(image_decodes_to(&images.rois[4].off, 73u, 301u, block_pixels));
        CHECK(image_decodes_to(&images.rois[4].on, 73u, 301u, block_on));
        CHECK(images.rois[5].off.present && images.rois[5].off.width == 8190u);
        CHECK(images.rois[5].on.present && images.rois[5].on.width == 8190u);
        CHECK(images.rois[5].ab.present && images.rois[5].ab.width == 16384u && images.rois[5].ab.height == 1u);
        CHECK(images.rois[5].diff.present && images.rois[5].diff.width == 8190u);
        /* Decode max_height OFF fully and check first/last rows and block seam. */
        {
            decoded_png decoded;
            CHECK(decode_png_image(&images.rois[3].off, &decoded));
            if (decoded.pixels != NULL) {
                uint32_t row;
                bool all_match = true;
                CHECK(decoded.width == 1u && decoded.height == 16384u);
                for (row = 0u; row < 16384u; ++row) {
                    if (decoded.pixels[(size_t)row * 3u] != (uint8_t)(row & 255u) ||
                        decoded.pixels[(size_t)row * 3u + 1u] != (uint8_t)((row >> 8) & 255u) ||
                        decoded.pixels[(size_t)row * 3u + 2u] != (uint8_t)((row * 7u + 3u) & 255u)) {
                        all_match = false;
                    }
                }
                CHECK(all_match);
                free(decoded.pixels);
            }
        }
        /* AB 16384x1: verify first/last columns and grey bar presence. */
        {
            decoded_png decoded;
            CHECK(decode_png_image(&images.rois[5].ab, &decoded));
            if (decoded.pixels != NULL) {
                CHECK(decoded.width == 16384u && decoded.height == 1u);
                CHECK(decoded.pixels[0] == (uint8_t)((0u * 37u + 3u * 11u) & 255u));
                CHECK(decoded.pixels[(8190u - 1u) * 3u] ==
                      (uint8_t)(((8190u - 1u) * 37u + 3u * 11u) & 255u));
                CHECK(decoded.pixels[8190u * 3u] == 128u && decoded.pixels[8191u * 3u] == 128u);
                CHECK(decoded.pixels[(8190u + 4u) * 3u] == (uint8_t)((0u * 37u + 4u * 11u) & 255u));
                free(decoded.pixels);
            }
        }
    }

    isp_eval_html_images_free(&images);
    isp_eval_html_report_free(&report);
    free(block_pixels);
    free(block_on);
    cleanup_topic();
}

/* ------------------------------------------------------------------------- */
/* Topic: corrupt (malformed/truncated PPMs, oversize source, continuation)  */
/* ------------------------------------------------------------------------- */

typedef enum corrupt_kind {
    CK_MISSING = 0,
    CK_EMPTY,
    CK_TRUNC_MAGIC,
    CK_P3,
    CK_P5,
    CK_P60,
    CK_COMMENT_HEADER,
    CK_COMMENT_MID,
    CK_MAXVAL_254,
    CK_MAXVAL_65535,
    CK_ZERO_WIDTH,
    CK_ZERO_HEIGHT,
    CK_DIM_OVER,
    CK_PIXEL_OVER,
    CK_NUM_OVER,
    CK_TRUNC_HEADER,
    CK_MISSING_MAXVAL_SEP,
    CK_BAD_MAGIC_DELIM,
    CK_BAD_WIDTH_DELIM,
    CK_TRUNC_PAYLOAD,
    CK_EXTRA_PAYLOAD,
    CK_NEGATIVE,
    CK_SOURCE_TOO_LARGE
} corrupt_kind;

static void write_uint_ppm_bytes(const char *path, const char *header, const uint8_t *payload, size_t payload_len)
{
    char buffer[256];
    size_t header_len = strlen(header);

    if (header_len + payload_len > sizeof(buffer)) {
        setup_fail("corrupt fixture too large for buffer");
    }
    memcpy(buffer, header, header_len);
    if (payload_len > 0u) {
        memcpy(buffer + header_len, payload, payload_len);
    }
    write_raw_file(path, buffer, header_len + payload_len);
}

static void write_corrupt_file(const char *path, corrupt_kind kind)
{
    static const uint8_t payload6[6] = {1u, 2u, 3u, 4u, 5u, 6u};
    static const uint8_t payload3[3] = {1u, 2u, 3u};

    switch (kind) {
    case CK_MISSING:
        remove_file(path);
        break;
    case CK_EMPTY:
        write_raw_file(path, "", 0u);
        break;
    case CK_TRUNC_MAGIC:
        write_raw_file(path, "P", 1u);
        break;
    case CK_P3:
        write_uint_ppm_bytes(path, "P3\n1 1\n255\n", payload3, sizeof(payload3));
        break;
    case CK_P5:
        write_uint_ppm_bytes(path, "P5\n1 1\n255\n", payload3, 1u);
        break;
    case CK_P60:
        write_uint_ppm_bytes(path, "P60 1 1 255\n", payload3, sizeof(payload3));
        break;
    case CK_COMMENT_HEADER:
        write_uint_ppm_bytes(path, "P6\n# comment\n1 1\n255\n", payload3, sizeof(payload3));
        break;
    case CK_COMMENT_MID:
        write_uint_ppm_bytes(path, "P6\n1 # mid\n1\n255\n", payload3, sizeof(payload3));
        break;
    case CK_MAXVAL_254:
        write_uint_ppm_bytes(path, "P6\n1 1\n254\n", payload3, sizeof(payload3));
        break;
    case CK_MAXVAL_65535:
        write_uint_ppm_bytes(path, "P6\n1 1\n65535\n", payload6, sizeof(payload6));
        break;
    case CK_ZERO_WIDTH:
        write_uint_ppm_bytes(path, "P6\n0 1\n255\n", NULL, 0u);
        break;
    case CK_ZERO_HEIGHT:
        write_uint_ppm_bytes(path, "P6\n1 0\n255\n", NULL, 0u);
        break;
    case CK_DIM_OVER:
        write_uint_ppm_bytes(path, "P6\n16385 1\n255\n", NULL, 0u);
        break;
    case CK_PIXEL_OVER:
        write_uint_ppm_bytes(path, "P6\n4097 1025\n255\n", NULL, 0u);
        break;
    case CK_NUM_OVER:
        write_uint_ppm_bytes(path, "P6\n4294967296 1\n255\n", NULL, 0u);
        break;
    case CK_TRUNC_HEADER:
        write_raw_file(path, "P6\n1 1\n25", 9u);
        break;
    case CK_MISSING_MAXVAL_SEP:
        write_raw_file(path, "P6\n1 1\n255", 10u);
        break;
    case CK_BAD_MAGIC_DELIM:
        write_uint_ppm_bytes(path, "P6x\n1 1\n255\n", payload3, sizeof(payload3));
        break;
    case CK_BAD_WIDTH_DELIM:
        write_uint_ppm_bytes(path, "P6\n1x 1\n255\n", payload3, sizeof(payload3));
        break;
    case CK_TRUNC_PAYLOAD:
        write_uint_ppm_bytes(path, "P6\n2 1\n255\n", payload6, 5u);
        break;
    case CK_EXTRA_PAYLOAD:
        {
            static const uint8_t payload7[7] = {1u, 2u, 3u, 4u, 5u, 6u, 7u};
            write_uint_ppm_bytes(path, "P6\n2 1\n255\n", payload7, sizeof(payload7));
        }
        break;
    case CK_NEGATIVE:
        write_uint_ppm_bytes(path, "P6\n-1 1\n255\n", payload3, sizeof(payload3));
        break;
    case CK_SOURCE_TOO_LARGE:
        write_zeros_file(path, (size_t)ISP_EVAL_HTML_MAX_IMAGE_SOURCE_BYTES + 1u);
        break;
    }
}

static void test_corrupt(void)
{
    static const struct {
        corrupt_kind kind;
        const char *name;
    } cases[] = {
        {CK_MISSING, "missing"},          {CK_EMPTY, "empty"},
        {CK_TRUNC_MAGIC, "trunc_magic"},  {CK_P3, "p3"},
        {CK_P5, "p5"},                    {CK_P60, "p60"},
        {CK_COMMENT_HEADER, "comment"},   {CK_COMMENT_MID, "comment_mid"},
        {CK_MAXVAL_254, "maxval254"},     {CK_MAXVAL_65535, "maxval65535"},
        {CK_ZERO_WIDTH, "zero_w"},        {CK_ZERO_HEIGHT, "zero_h"},
        {CK_DIM_OVER, "dim_over"},        {CK_PIXEL_OVER, "pixel_over"},
        {CK_NUM_OVER, "num_over"},        {CK_TRUNC_HEADER, "trunc_header"},
        {CK_MISSING_MAXVAL_SEP, "no_sep"}, {CK_BAD_MAGIC_DELIM, "bad_magic_delim"},
        {CK_BAD_WIDTH_DELIM, "bad_width_delim"}, {CK_TRUNC_PAYLOAD, "trunc_payload"},
        {CK_EXTRA_PAYLOAD, "extra_payload"}, {CK_NEGATIVE, "negative"},
        {CK_SOURCE_TOO_LARGE, "source_too_large"},
    };
    char crops_dir[1024];
    char off_path[1024];
    size_t i;

    prepare_topic("corrupt");
    path_join(crops_dir, sizeof(crops_dir), g_root, "crops");
    make_dir(crops_dir);

    for (i = 0u; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        isp_eval_html_report report;
        isp_eval_html_images images;
        isp_eval_error err;
        isp_eval_status status;

        write_roi_set(crops_dir, "r", 1u, 1u, k_tiny_off, k_tiny_on);
        crop_path(off_path, sizeof(off_path), crops_dir, "r", "off");
        write_corrupt_file(off_path, cases[i].kind);

        init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
        (void)add_valid_crop(&report, "r");
        isp_eval_html_images_init(&images);
        isp_eval_error_clear(&err);
        status = isp_eval_html_load_crop_images(g_root, &report, &images, &err);
        if (status != ISP_EVAL_OK || images.roi_count != 1u || images.rois[0].off.present ||
            images.rois[0].off.error[0] == '\0' || images.rois[0].off.data_uri != NULL ||
            images.rois[0].off.width != 0u || images.rois[0].off.height != 0u) {
            fprintf(stderr, "corrupt case [%s] failed: status=%d count=%lu present=%d err=[%s]\n",
                    cases[i].name, (int)status, (unsigned long)images.roi_count,
                    images.roi_count > 0u ? (int)images.rois[0].off.present : -1,
                    images.roi_count > 0u ? images.rois[0].off.error : "(none)");
        }
        CHECK(status == ISP_EVAL_OK);
        CHECK(images.roi_count == 1u);
        if (images.roi_count == 1u) {
            CHECK(!images.rois[0].off.present);
            CHECK(images.rois[0].off.error[0] != '\0');
            CHECK(images.rois[0].off.data_uri == NULL);
            CHECK(images.rois[0].off.width == 0u && images.rois[0].off.height == 0u);
            CHECK(strchr(images.rois[0].off.error, '/') == NULL);
            CHECK(strchr(images.rois[0].off.error, '\\') == NULL);
            CHECK(!contains_text(images.rois[0].off.error, g_root));
            CHECK(strlen(images.rois[0].off.error) < sizeof(images.rois[0].off.error));
            /* One corrupt image never blocks the other three of the same ROI. */
            CHECK(images.rois[0].on.present);
            CHECK(images.rois[0].ab.present);
            CHECK(images.rois[0].diff.present);
            CHECK(image_decodes_to(&images.rois[0].on, 1u, 1u, k_tiny_on));
        }
        isp_eval_html_images_free(&images);
        isp_eval_html_report_free(&report);
    }

    /* All four images of an ROI corrupt/unavailable: honest placeholders only. */
    {
        isp_eval_html_report report;
        isp_eval_html_images images;
        isp_eval_error err;
        isp_eval_status status;
        char *html = NULL;
        size_t html_len = 0u;

        write_roi_set(crops_dir, "r", 1u, 1u, k_tiny_off, k_tiny_on);
        crop_path(off_path, sizeof(off_path), crops_dir, "r", "off");
        write_corrupt_file(off_path, CK_COMMENT_HEADER);
        crop_path(off_path, sizeof(off_path), crops_dir, "r", "on");
        write_corrupt_file(off_path, CK_P3);
        crop_path(off_path, sizeof(off_path), crops_dir, "r", "ab");
        remove_file(off_path);
        crop_path(off_path, sizeof(off_path), crops_dir, "r", "diff");
        write_corrupt_file(off_path, CK_TRUNC_PAYLOAD);
        init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
        (void)add_valid_crop(&report, "r");
        isp_eval_html_images_init(&images);
        isp_eval_error_clear(&err);
        status = isp_eval_html_load_crop_images(g_root, &report, &images, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(images.roi_count == 1u);
        if (images.roi_count == 1u) {
            CHECK(!images.rois[0].off.present && !images.rois[0].on.present);
            CHECK(!images.rois[0].ab.present && !images.rois[0].diff.present);
            CHECK(images.rois[0].off.error[0] != '\0' && images.rois[0].on.error[0] != '\0');
            CHECK(images.rois[0].ab.error[0] != '\0' && images.rois[0].diff.error[0] != '\0');
        }
        isp_eval_error_clear(&err);
        CHECK(isp_eval_html_render(&report, &images, &html, &html_len, &err) == ISP_EVAL_OK);
        if (html != NULL) {
            CHECK(count_occurrences(html, "<img ") == 0u);
            CHECK(count_occurrences(html, "该图不可用：") == 4u);
            isp_eval_html_free(html);
        }
        isp_eval_html_images_free(&images);
        isp_eval_html_report_free(&report);
    }

    cleanup_topic();
}

/* ------------------------------------------------------------------------- */
/* Topic: missing (missing files, crops dir, no-image trace/log)             */
/* ------------------------------------------------------------------------- */

static void test_missing(void)
{
    char crops_dir[1024];
    char absent_dir[1024];
    char file_dir[1024];
    char file_crops[1024];
    char path[1024];
    isp_eval_html_report report;
    isp_eval_html_images images;
    isp_eval_error err;
    isp_eval_status status;
    char *html = NULL;
    size_t html_len = 0u;

    prepare_topic("missing");
    path_join(crops_dir, sizeof(crops_dir), g_root, "crops");
    make_dir(crops_dir);
    path_join(absent_dir, sizeof(absent_dir), g_root, "no_crops_dir");
    make_dir(absent_dir);
    path_join(file_dir, sizeof(file_dir), g_root, "crops_is_file");
    make_dir(file_dir);
    path_join(file_crops, sizeof(file_crops), file_dir, "crops");
    write_raw_file(file_crops, "not a directory", 15u);

    /* Decoy unreferenced valid file must be ignored. */
    write_roi_set(crops_dir, "decoy", 1u, 1u, k_corner_off, k_corner_on);

    write_roi_set(crops_dir, "ok", 1u, 1u, k_tiny_off, k_tiny_on);
    write_roi_set(crops_dir, "partial", 1u, 1u, k_tiny_on, k_tiny_off);

    init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
    (void)add_valid_crop(&report, "ok");
    (void)add_valid_crop(&report, "gone");
    (void)add_valid_crop(&report, "partial");
    crop_path(path, sizeof(path), crops_dir, "partial", "diff");
    remove_file(path);

    isp_eval_html_images_init(&images);
    isp_eval_error_clear(&err);
    status = isp_eval_html_load_crop_images(g_root, &report, &images, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(images.roi_count == 3u);
    if (images.roi_count == 3u) {
        CHECK_STR_EQ(images.rois[0].roi, "ok");
        CHECK(images.rois[0].off.present && images.rois[0].on.present);
        CHECK(images.rois[0].ab.present && images.rois[0].diff.present);
        CHECK_STR_EQ(images.rois[1].roi, "gone");
        CHECK(!images.rois[1].off.present && !images.rois[1].on.present);
        CHECK(!images.rois[1].ab.present && !images.rois[1].diff.present);
        CHECK(images.rois[1].off.error[0] != '\0');
        CHECK(strstr(images.rois[1].off.error, "missing") != NULL);
        CHECK_STR_EQ(images.rois[2].roi, "partial");
        CHECK(images.rois[2].off.present && images.rois[2].on.present && images.rois[2].ab.present);
        CHECK(!images.rois[2].diff.present && images.rois[2].diff.error[0] != '\0');
        CHECK(images.rois[2].off.data_uri != NULL);
    }

    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_render(&report, &images, &html, &html_len, &err) == ISP_EVAL_OK);
    if (html != NULL) {
        CHECK(count_occurrences(html, "<img src=\"data:image/png;base64,") == 7u);
        CHECK(contains_text(html, "该图不可用："));
        CHECK(contains_text(html, "ROI：<code>gone</code>"));
        CHECK(contains_text(html, "crop file missing"));
        isp_eval_html_free(html);
        html = NULL;
    }
    isp_eval_html_images_free(&images);
    isp_eval_html_report_free(&report);

    /* Missing crops directory under an existing input directory. */
    init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
    (void)add_valid_crop(&report, "ok");
    isp_eval_html_images_init(&images);
    isp_eval_error_clear(&err);
    status = isp_eval_html_load_crop_images(absent_dir, &report, &images, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(images.roi_count == 1u);
    if (images.roi_count == 1u) {
        CHECK(!images.rois[0].off.present && !images.rois[0].diff.present);
        CHECK(images.rois[0].off.error[0] != '\0');
        CHECK(strstr(images.rois[0].off.error, "missing") != NULL);
    }
    isp_eval_html_images_free(&images);
    isp_eval_html_report_free(&report);

    /* Nonexistent input directory itself. */
    init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
    (void)add_valid_crop(&report, "ok");
    isp_eval_html_images_init(&images);
    isp_eval_error_clear(&err);
    status = isp_eval_html_load_crop_images("/nonexistent_report_dir_xyz", &report, &images, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(images.roi_count == 1u);
    if (images.roi_count == 1u) {
        CHECK(!images.rois[0].off.present);
        CHECK(images.rois[0].off.error[0] != '\0');
    }
    isp_eval_html_images_free(&images);
    isp_eval_html_report_free(&report);

    /* crops path is a regular file rather than a directory. */
    init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
    (void)add_valid_crop(&report, "ok");
    isp_eval_html_images_init(&images);
    isp_eval_error_clear(&err);
    status = isp_eval_html_load_crop_images(file_dir, &report, &images, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(images.roi_count == 1u);
    if (images.roi_count == 1u) {
        CHECK(!images.rois[0].off.present);
        CHECK(images.rois[0].off.error[0] != '\0');
        CHECK(strstr(images.rois[0].off.error, "directory") != NULL);
    }
    isp_eval_html_images_free(&images);
    isp_eval_html_report_free(&report);

    /* Trailing slash on input_dir must keep the same result. */
    {
        char with_slash[1100];
        int written = snprintf(with_slash, sizeof(with_slash), "%s/", g_root);
        CHECK(written > 0 && (size_t)written < sizeof(with_slash));
        init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
        (void)add_valid_crop(&report, "ok");
        isp_eval_html_images_init(&images);
        isp_eval_error_clear(&err);
        status = isp_eval_html_load_crop_images(with_slash, &report, &images, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(images.roi_count == 1u);
        if (images.roi_count == 1u) {
            CHECK(images.rois[0].off.present);
            CHECK(image_decodes_to(&images.rois[0].off, 1u, 1u, k_tiny_off));
        }
        isp_eval_html_images_free(&images);
        isp_eval_html_report_free(&report);
    }

    /* No-image log/trace report: crop_count == 0 reads nothing and returns OK. */
    {
        isp_eval_html_report trace;
        isp_eval_html_images empty_images;

        init_report(&trace, ISP_EVAL_HTML_KIND_TRACE);
        isp_eval_html_images_init(&empty_images);
        isp_eval_error_clear(&err);
        status = isp_eval_html_load_crop_images("/nonexistent_trace_report_dir_xyz", &trace, &empty_images, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(empty_images.roi_count == 0u);
        CHECK(empty_images.rois == NULL);
        CHECK(empty_images.error[0] == '\0');
        CHECK(err.status == ISP_EVAL_OK);
        CHECK(err.message[0] == '\0');
        isp_eval_html_images_free(&empty_images);
        isp_eval_html_report_free(&trace);

        /* Image report with no crops also does nothing, even for a remote-looking path. */
        init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
        isp_eval_html_images_init(&images);
        isp_eval_error_clear(&err);
        status = isp_eval_html_load_crop_images("\\\\server\\share\\report", &report, &images, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(images.roi_count == 0u);
        CHECK(images.rois == NULL);
        isp_eval_html_images_free(&images);
        isp_eval_html_report_free(&report);
    }

    cleanup_topic();
}

/* ------------------------------------------------------------------------- */
/* Topic: paths (strict refs, traversal, symlinks/reparse, invalid ROI)      */
/* ------------------------------------------------------------------------- */

static void test_paths(void)
{
    char crops_dir[1024];
    char outside_dir[1024];
    char target[1024];
    isp_eval_html_report report;
    isp_eval_html_images images;
    isp_eval_error err;
    isp_eval_status status;
    static const char *const bad_refs[] = {
        "../outside/victim_off.ppm",
        "crops/../outside/victim_off.ppm",
        "crops\\victim_off.ppm",
        "crops/sub/victim_off.ppm",
        "crops/other_off.ppm",
        "crops/victim_off.PPM",
        "crops/victim_off.ppm ",
        "victim_off.ppm",
        "./crops/victim_off.ppm",
        "/etc/passwd",
        "C:/Windows/win.ini",
    };
    size_t i;

    prepare_topic("paths");
    path_join(crops_dir, sizeof(crops_dir), g_root, "crops");
    make_dir(crops_dir);
    path_join(outside_dir, sizeof(outside_dir), g_root, "outside");
    make_dir(outside_dir);

    /* Distinct outside pixels detect any accidental external read. */
    {
        static const uint8_t outside_off[3] = {9u, 9u, 9u};
        static const uint8_t outside_on[3] = {8u, 8u, 8u};
        write_roi_set(crops_dir, "victim", 1u, 1u, k_tiny_off, k_tiny_on);
        write_roi_set(outside_dir, "victim", 1u, 1u, outside_off, outside_on);
    }

    /* Baseline valid refs load correctly. */
    init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
    (void)add_valid_crop(&report, "victim");
    isp_eval_html_images_init(&images);
    isp_eval_error_clear(&err);
    status = isp_eval_html_load_crop_images(g_root, &report, &images, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(images.roi_count == 1u);
    if (images.roi_count == 1u) {
        CHECK(images.rois[0].off.present && images.rois[0].on.present);
        CHECK(images.rois[0].ab.present && images.rois[0].diff.present);
        CHECK(image_decodes_to(&images.rois[0].off, 1u, 1u, k_tiny_off));
    }
    isp_eval_html_images_free(&images);
    isp_eval_html_report_free(&report);

    /* Every non-canonical/out-of-bounds ref is rejected without reading. */
    for (i = 0u; i < sizeof(bad_refs) / sizeof(bad_refs[0]); ++i) {
        isp_eval_html_crop_entry *entry;
        init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
        entry = add_valid_crop(&report, "victim");
        set_text(entry->off_ref, sizeof(entry->off_ref), bad_refs[i]);
        isp_eval_html_images_init(&images);
        isp_eval_error_clear(&err);
        status = isp_eval_html_load_crop_images(g_root, &report, &images, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(images.roi_count == 1u);
        if (images.roi_count == 1u) {
            CHECK(!images.rois[0].off.present);
            CHECK(images.rois[0].off.data_uri == NULL);
            CHECK(images.rois[0].off.error[0] != '\0');
            CHECK(strchr(images.rois[0].off.error, '/') == NULL);
            CHECK(images.rois[0].on.present && images.rois[0].ab.present && images.rois[0].diff.present);
            CHECK(image_decodes_to(&images.rois[0].on, 1u, 1u, k_tiny_on));
        }
        isp_eval_html_images_free(&images);
        isp_eval_html_report_free(&report);
    }

    /* Absolute ref constructed from the real outside path is also rejected. */
    {
        isp_eval_html_crop_entry *entry;
        char abs_ref[ISP_EVAL_HTML_REF_MAX];
        crop_path(target, sizeof(target), outside_dir, "victim", "off");
        if (strlen(target) < sizeof(abs_ref)) {
            init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
            entry = add_valid_crop(&report, "victim");
            set_text(entry->off_ref, sizeof(entry->off_ref), target);
            isp_eval_html_images_init(&images);
            isp_eval_error_clear(&err);
            status = isp_eval_html_load_crop_images(g_root, &report, &images, &err);
            CHECK(status == ISP_EVAL_OK);
            if (images.roi_count == 1u) {
                CHECK(!images.rois[0].off.present);
                CHECK(images.rois[0].on.present);
            }
            isp_eval_html_images_free(&images);
            isp_eval_html_report_free(&report);
        }
    }

    /* Ref buffer without a terminating NUL is rejected safely. */
    {
        isp_eval_html_crop_entry *entry;
        init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
        entry = add_valid_crop(&report, "victim");
        memset(entry->off_ref, 'A', sizeof(entry->off_ref));
        isp_eval_html_images_init(&images);
        isp_eval_error_clear(&err);
        status = isp_eval_html_load_crop_images(g_root, &report, &images, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(images.roi_count == 1u);
        if (images.roi_count == 1u) {
            CHECK(!images.rois[0].off.present);
            CHECK(images.rois[0].off.error[0] != '\0');
            CHECK(images.rois[0].on.present);
        }
        isp_eval_html_images_free(&images);
        isp_eval_html_report_free(&report);
    }

    /* Invalid ROI names never open files and mark all four slots unavailable. */
    {
        static const char *const bad_rois[] = {"../evil", "a/b", "a b", ".", ".."};
        size_t r;
        for (r = 0u; r < sizeof(bad_rois) / sizeof(bad_rois[0]); ++r) {
            isp_eval_html_crop_entry *entry;
            char ref[ISP_EVAL_HTML_REF_MAX];
            size_t k;
            init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
            entry = isp_eval_html_report_add_crop(&report, bad_rois[r]);
            if (entry == NULL) {
                setup_fail("cannot add invalid-roi test crop");
            }
            build_ref(ref, sizeof(ref), bad_rois[r], "off");
            set_text(entry->off_ref, sizeof(entry->off_ref), ref);
            build_ref(ref, sizeof(ref), bad_rois[r], "on");
            set_text(entry->on_ref, sizeof(entry->on_ref), ref);
            build_ref(ref, sizeof(ref), bad_rois[r], "ab");
            set_text(entry->ab_ref, sizeof(entry->ab_ref), ref);
            build_ref(ref, sizeof(ref), bad_rois[r], "diff");
            set_text(entry->diff_ref, sizeof(entry->diff_ref), ref);
            /* Also plant a real file reachable via a naive "../evil" join. */
            write_roi_set(outside_dir, "evil", 1u, 1u, k_corner_off, k_corner_on);
            isp_eval_html_images_init(&images);
            isp_eval_error_clear(&err);
            status = isp_eval_html_load_crop_images(g_root, &report, &images, &err);
            CHECK(status == ISP_EVAL_OK);
            CHECK(images.roi_count == 1u);
            if (images.roi_count == 1u) {
                isp_eval_html_image *slots[4];
                slots[0] = &images.rois[0].off;
                slots[1] = &images.rois[0].on;
                slots[2] = &images.rois[0].ab;
                slots[3] = &images.rois[0].diff;
                CHECK_STR_EQ(images.rois[0].roi, bad_rois[r]);
                for (k = 0u; k < 4u; ++k) {
                    CHECK(!slots[k]->present);
                    CHECK(slots[k]->error[0] != '\0');
                    CHECK(slots[k]->data_uri == NULL);
                }
            }
            isp_eval_html_images_free(&images);
            isp_eval_html_report_free(&report);
        }
    }

    /* 63-character ROI name (maximum) is valid and loads normally. */
    {
        char roi63[64];
        char ref[ISP_EVAL_HTML_REF_MAX];
        isp_eval_html_crop_entry *entry;
        memset(roi63, 'r', 63u);
        roi63[63] = '\0';
        write_roi_set(crops_dir, roi63, 1u, 1u, k_tiny_off, k_tiny_on);
        init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
        entry = isp_eval_html_report_add_crop(&report, roi63);
        if (entry == NULL) {
            setup_fail("cannot add 63-char ROI");
        }
        build_ref(ref, sizeof(ref), roi63, "off");
        set_text(entry->off_ref, sizeof(entry->off_ref), ref);
        build_ref(ref, sizeof(ref), roi63, "on");
        set_text(entry->on_ref, sizeof(entry->on_ref), ref);
        build_ref(ref, sizeof(ref), roi63, "ab");
        set_text(entry->ab_ref, sizeof(entry->ab_ref), ref);
        build_ref(ref, sizeof(ref), roi63, "diff");
        set_text(entry->diff_ref, sizeof(entry->diff_ref), ref);
        isp_eval_html_images_init(&images);
        isp_eval_error_clear(&err);
        status = isp_eval_html_load_crop_images(g_root, &report, &images, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(images.roi_count == 1u);
        if (images.roi_count == 1u) {
            CHECK_STR_EQ(images.rois[0].roi, roi63);
            CHECK(images.rois[0].off.present);
            CHECK(image_decodes_to(&images.rois[0].off, 1u, 1u, k_tiny_off));
        }
        isp_eval_html_images_free(&images);
        isp_eval_html_report_free(&report);
    }

    /* Symlinked/junctioned crops directory pointing outside is rejected. */
    {
        char link_case[1024];
        char external_crops[1024];
        char link_crops[1024];
        static const uint8_t ext_off[3] = {7u, 7u, 7u};
        static const uint8_t ext_on[3] = {6u, 6u, 6u};
        bool created;

        path_join(link_case, sizeof(link_case), g_root, "link_case");
        make_dir(link_case);
        path_join(external_crops, sizeof(external_crops), g_root, "external_crops");
        make_dir(external_crops);
        path_join(link_crops, sizeof(link_crops), link_case, "crops");
        write_roi_set(external_crops, "victim", 1u, 1u, ext_off, ext_on);
        created = make_dir_link(link_crops, external_crops);
        CHECK(created);
        if (created) {
            isp_eval_html_crop_entry *entry;
            init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
            entry = add_valid_crop(&report, "victim");
            (void)entry;
            isp_eval_html_images_init(&images);
            isp_eval_error_clear(&err);
            status = isp_eval_html_load_crop_images(link_case, &report, &images, &err);
            CHECK(status == ISP_EVAL_OK);
            CHECK(images.roi_count == 1u);
            if (images.roi_count == 1u) {
                size_t k;
                isp_eval_html_image *slots[4];
                slots[0] = &images.rois[0].off;
                slots[1] = &images.rois[0].on;
                slots[2] = &images.rois[0].ab;
                slots[3] = &images.rois[0].diff;
                for (k = 0u; k < 4u; ++k) {
                    CHECK(!slots[k]->present);
                    CHECK(slots[k]->data_uri == NULL);
                    CHECK(slots[k]->error[0] != '\0');
                    if (slots[k]->error[0] != '\0') {
                        CHECK(strstr(slots[k]->error, "symlink") != NULL ||
                              strstr(slots[k]->error, "reparse") != NULL);
                    }
                }
            }
            isp_eval_html_images_free(&images);
            isp_eval_html_report_free(&report);
            /* Remove the link before removing the external target directory. */
            remove_tree(link_case);
        }
        remove_tree(external_crops);
        remove_tree(link_case);
    }

    /* Symlinked crop file pointing outside is rejected when supported. */
    {
        char file_case[1024];
        char file_crops[1024];
        char link_off[1024];
        char external_off[1024];
        bool created;

        path_join(file_case, sizeof(file_case), g_root, "file_link_case");
        make_dir(file_case);
        path_join(file_crops, sizeof(file_crops), file_case, "crops");
        make_dir(file_crops);
        write_roi_set(file_crops, "victim", 1u, 1u, k_tiny_off, k_tiny_on);
        crop_path(link_off, sizeof(link_off), file_crops, "victim", "off");
        crop_path(external_off, sizeof(external_off), outside_dir, "victim", "off");
        remove_file(link_off);
        created = make_file_link(link_off, external_off);
        if (created) {
            isp_eval_html_crop_entry *entry;
            init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
            entry = add_valid_crop(&report, "victim");
            (void)entry;
            isp_eval_html_images_init(&images);
            isp_eval_error_clear(&err);
            status = isp_eval_html_load_crop_images(file_case, &report, &images, &err);
            CHECK(status == ISP_EVAL_OK);
            CHECK(images.roi_count == 1u);
            if (images.roi_count == 1u) {
                CHECK(!images.rois[0].off.present);
                CHECK(images.rois[0].off.data_uri == NULL);
                CHECK(images.rois[0].off.error[0] != '\0');
                if (images.rois[0].off.error[0] != '\0') {
                    CHECK(strstr(images.rois[0].off.error, "symlink") != NULL ||
                          strstr(images.rois[0].off.error, "reparse") != NULL);
                }
                CHECK(images.rois[0].on.present && images.rois[0].ab.present && images.rois[0].diff.present);
            }
            isp_eval_html_images_free(&images);
            isp_eval_html_report_free(&report);
        } else {
            fprintf(stderr, "note: file symlink could not be created; skipping file-symlink assertion\n");
        }
        remove_tree(file_case);
    }

    /* A directory where a crop file is expected is never read as an image. */
    {
        char dir_case[1024];
        char dir_crops[1024];
        char dir_off[1024];
        isp_eval_html_crop_entry *entry;

        path_join(dir_case, sizeof(dir_case), g_root, "dir_case");
        make_dir(dir_case);
        path_join(dir_crops, sizeof(dir_crops), dir_case, "crops");
        make_dir(dir_crops);
        write_roi_set(dir_crops, "victim", 1u, 1u, k_tiny_off, k_tiny_on);
        crop_path(dir_off, sizeof(dir_off), dir_crops, "victim", "off");
        remove_file(dir_off);
        make_dir(dir_off);
        init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
        entry = add_valid_crop(&report, "victim");
        (void)entry;
        isp_eval_html_images_init(&images);
        isp_eval_error_clear(&err);
        status = isp_eval_html_load_crop_images(dir_case, &report, &images, &err);
        CHECK(status == ISP_EVAL_OK);
        CHECK(images.roi_count == 1u);
        if (images.roi_count == 1u) {
            CHECK(!images.rois[0].off.present);
            CHECK(images.rois[0].off.error[0] != '\0');
            CHECK(images.rois[0].on.present && images.rois[0].ab.present && images.rois[0].diff.present);
        }
        isp_eval_html_images_free(&images);
        isp_eval_html_report_free(&report);
    }

    /* Reject remote, UNC and device prefix spellings before any crop I/O. */
    {
        const char *const paths[] = {"\\\\server.invalid\\share\\report", "//server.invalid/share/report",
                                     "\\\\?\\C:\\report", "\\\\.\\C:\\report", "/\\server.invalid/share/report"};
        size_t i;

        for (i = 0u; i < sizeof(paths) / sizeof(paths[0]); ++i) {
            init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
            (void)add_valid_crop(&report, "victim");
            isp_eval_html_images_init(&images);
            isp_eval_error_clear(&err);
            status = isp_eval_html_load_crop_images(paths[i], &report, &images, &err);
            CHECK(status == ISP_EVAL_ERR_INVALID_ARG);
            CHECK(strstr(err.message, "remote or device input directories") != NULL);
            CHECK(images.roi_count == 0u);
            isp_eval_html_images_free(&images);
            isp_eval_html_report_free(&report);
        }
    }

    cleanup_topic();
}

/* ------------------------------------------------------------------------- */
/* Topic: limits (source/URI/cumulative limits, rollback, API counts)        */
/* ------------------------------------------------------------------------- */

static char *make_fake_uri(size_t len)
{
    char *uri = (char *)malloc(len + 1u);
    size_t i;

    if (uri == NULL) {
        setup_fail("out of memory building fake URI");
    }
    memcpy(uri, "data:image/png;base64,", 22u);
    for (i = 22u; i < len; ++i) {
        uri[i] = 'A';
    }
    uri[len] = '\0';
    return uri;
}

static void test_limits(void)
{
    char crops_dir[1024];
    char off_path[1024];
    isp_eval_html_report report;
    isp_eval_html_images images;
    isp_eval_error err;
    isp_eval_status status;

    prepare_topic("limits");
    path_join(crops_dir, sizeof(crops_dir), g_root, "crops");
    make_dir(crops_dir);

    /* Source byte limit: file size MAX_SOURCE+1 is rejected non-fatally. */
    write_roi_set(crops_dir, "r", 1u, 1u, k_tiny_off, k_tiny_on);
    crop_path(off_path, sizeof(off_path), crops_dir, "r", "off");
    write_zeros_file(off_path, (size_t)ISP_EVAL_HTML_MAX_IMAGE_SOURCE_BYTES + 1u);
    init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
    (void)add_valid_crop(&report, "r");
    isp_eval_html_images_init(&images);
    isp_eval_error_clear(&err);
    status = isp_eval_html_load_crop_images(g_root, &report, &images, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(images.roi_count == 1u);
    if (images.roi_count == 1u) {
        CHECK(!images.rois[0].off.present);
        CHECK(images.rois[0].off.error[0] != '\0');
        CHECK(contains_text(images.rois[0].off.error, "source size"));
        CHECK(images.rois[0].on.present);
    }
    isp_eval_html_images_free(&images);
    isp_eval_html_report_free(&report);

    /* Per-image data URI limit: valid 8191x512 PPM source under the 12 MiB
     * file limit, but its lossless PNG base64 URI exceeds 16 MiB. Non-fatal. */
    write_roi_set(crops_dir, "r", 1u, 1u, k_tiny_off, k_tiny_on);
    write_ppm_zeros(off_path, 8191u, 512u);
    init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
    (void)add_valid_crop(&report, "r");
    isp_eval_html_images_init(&images);
    isp_eval_error_clear(&err);
    status = isp_eval_html_load_crop_images(g_root, &report, &images, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(images.roi_count == 1u);
    if (images.roi_count == 1u) {
        CHECK(!images.rois[0].off.present);
        CHECK(images.rois[0].off.data_uri == NULL);
        CHECK(images.rois[0].off.error[0] != '\0');
        CHECK(contains_text(images.rois[0].off.error, "data URI"));
        CHECK(images.rois[0].on.present);
    }
    isp_eval_html_images_free(&images);
    isp_eval_html_report_free(&report);

    /* Appending to a non-empty images array keeps existing entries and adds
     * new ROI entries in order. */
    write_roi_set(crops_dir, "r", 1u, 1u, k_tiny_off, k_tiny_on);
    init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
    (void)add_valid_crop(&report, "r");
    isp_eval_html_images_init(&images);
    {
        isp_eval_html_roi_images *pre = isp_eval_html_images_add_roi(&images, "pre");
        if (pre == NULL) {
            setup_fail("cannot add pre-populated ROI");
        }
        pre->off.present = true;
        set_text(pre->off.mime, sizeof(pre->off.mime), "image/png");
        pre->off.width = 1u;
        pre->off.height = 1u;
        pre->off.data_uri = make_fake_uri(26u);
    }
    isp_eval_error_clear(&err);
    status = isp_eval_html_load_crop_images(g_root, &report, &images, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(images.roi_count == 2u);
    if (images.roi_count == 2u) {
        CHECK_STR_EQ(images.rois[0].roi, "pre");
        CHECK(images.rois[0].off.present);
        CHECK_STR_EQ(images.rois[0].off.data_uri, "data:image/png;base64,AAAA");
        CHECK_STR_EQ(images.rois[1].roi, "r");
        CHECK(images.rois[1].off.present);
        CHECK(image_decodes_to(&images.rois[1].off, 1u, 1u, k_tiny_off));
    }
    isp_eval_html_images_free(&images);
    isp_eval_html_report_free(&report);

    /* Cumulative embedded data URI limit: pre-existing bytes + new images
     * over total limit is fatal UNSUPPORTED, after freeing partial additions
     * and leaving pre-existing entries intact. */
    {
        size_t uri_1x1 = 118u; /* computed independently from PNG layout in test */
        size_t preload = (size_t)ISP_EVAL_HTML_MAX_TOTAL_IMAGE_BYTES - 2u * uri_1x1;
        isp_eval_html_roi_images *pre;

        init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
        (void)add_valid_crop(&report, "r");
        isp_eval_html_images_init(&images);
        pre = isp_eval_html_images_add_roi(&images, "pre");
        if (pre == NULL) {
            setup_fail("cannot add cumulative pre ROI");
        }
        pre->off.present = true;
        set_text(pre->off.mime, sizeof(pre->off.mime), "image/png");
        pre->off.width = 1u;
        pre->off.height = 1u;
        pre->off.data_uri = make_fake_uri(preload);
        isp_eval_error_clear(&err);
        status = isp_eval_html_load_crop_images(g_root, &report, &images, &err);
        CHECK(status == ISP_EVAL_ERR_UNSUPPORTED);
        CHECK(err.message[0] != '\0');
        CHECK(images.roi_count == 1u);
        if (images.roi_count == 1u) {
            CHECK_STR_EQ(images.rois[0].roi, "pre");
            CHECK(images.rois[0].off.data_uri != NULL);
            CHECK(images.rois[0].off.data_uri[0] == 'd');
        }
        isp_eval_html_images_free(&images);
        isp_eval_html_report_free(&report);
    }

    /* Out array already at maximum crop limit is rejected as invalid arg. */
    {
        size_t i;
        init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
        (void)add_valid_crop(&report, "r");
        isp_eval_html_images_init(&images);
        for (i = 0u; i < (size_t)ISP_EVAL_HTML_MAX_CROPS; ++i) {
            char name[16];
            (void)snprintf(name, sizeof(name), "pre%lu", (unsigned long)i);
            if (isp_eval_html_images_add_roi(&images, name) == NULL) {
                setup_fail("cannot fill image ROI array");
            }
        }
        isp_eval_error_clear(&err);
        status = isp_eval_html_load_crop_images(g_root, &report, &images, &err);
        CHECK(status == ISP_EVAL_ERR_INVALID_ARG);
        CHECK(images.roi_count == (size_t)ISP_EVAL_HTML_MAX_CROPS);
        isp_eval_html_images_free(&images);
        isp_eval_html_report_free(&report);
    }

    cleanup_topic();
}

/* ------------------------------------------------------------------------- */
/* Topic: api (argument validation, no-crop no-read, malformed model)        */
/* ------------------------------------------------------------------------- */

static void test_api(void)
{
    isp_eval_html_report report;
    isp_eval_html_report empty_report;
    isp_eval_html_images images;
    isp_eval_html_images bad_images;
    isp_eval_error err;
    isp_eval_status status;
    char *html = NULL;
    size_t html_len = 0u;
    static const char filler[] = "/nonexistent_input_dir_for_api_test";

    prepare_topic("api");

    init_report(&report, ISP_EVAL_HTML_KIND_IMAGE_RUN);
    (void)add_valid_crop(&report, "r");
    isp_eval_html_images_init(&images);

    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_load_crop_images(NULL, &report, &images, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(err.message[0] != '\0');
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_load_crop_images("", &report, &images, &err) == ISP_EVAL_ERR_INVALID_ARG);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_load_crop_images(filler, NULL, &images, &err) == ISP_EVAL_ERR_INVALID_ARG);
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_load_crop_images(filler, &report, NULL, &err) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_html_load_crop_images(NULL, &report, &images, NULL) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_html_load_crop_images(filler, NULL, &images, NULL) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(isp_eval_html_load_crop_images(filler, &report, NULL, NULL) == ISP_EVAL_ERR_INVALID_ARG);
    CHECK(images.roi_count == 0u);
    CHECK(images.rois == NULL);

    /* Count over documented limit. */
    report.crop_count = (size_t)ISP_EVAL_HTML_MAX_CROPS + 1u;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_load_crop_images(filler, &report, &images, &err) == ISP_EVAL_ERR_INVALID_ARG);
    report.crop_count = 1u;

    /* Inconsistent output model. */
    memset(&bad_images, 0, sizeof(bad_images));
    bad_images.roi_count = 1u;
    bad_images.rois = NULL;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_load_crop_images(filler, &report, &bad_images, &err) == ISP_EVAL_ERR_INVALID_ARG);
    bad_images.roi_count = (size_t)ISP_EVAL_HTML_MAX_CROPS + 1u;
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_load_crop_images(filler, &report, &bad_images, &err) == ISP_EVAL_ERR_INVALID_ARG);

    /* Structurally invalid ROI model: empty and non-NUL-terminated. */
    isp_eval_html_report_init(&empty_report);
    empty_report.kind = ISP_EVAL_HTML_KIND_IMAGE_RUN;
    empty_report.crop_count = 1u;
    memset(empty_report.crops[0].roi, 0, sizeof(empty_report.crops[0].roi));
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_load_crop_images(filler, &empty_report, &images, &err) == ISP_EVAL_ERR_INVALID_ARG);
    memset(empty_report.crops[0].roi, 'r', sizeof(empty_report.crops[0].roi));
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_load_crop_images(filler, &empty_report, &images, &err) == ISP_EVAL_ERR_INVALID_ARG);

    /* Valid empty report (trace/no crops) with a nonexistent directory: OK. */
    init_report(&empty_report, ISP_EVAL_HTML_KIND_TRACE);
    isp_eval_error_clear(&err);
    status = isp_eval_html_load_crop_images(filler, &empty_report, &images, &err);
    CHECK(status == ISP_EVAL_OK);
    CHECK(images.roi_count == 0u);
    CHECK(images.rois == NULL);
    CHECK(err.status == ISP_EVAL_OK);
    isp_eval_html_report_free(&empty_report);

    /* Render with NULL images remains honest placeholder behavior. */
    isp_eval_error_clear(&err);
    CHECK(isp_eval_html_render(&report, NULL, &html, &html_len, &err) == ISP_EVAL_OK);
    if (html != NULL) {
        CHECK(count_occurrences(html, "<img ") == 0u);
        CHECK(count_occurrences(html, "该图不可用：") == 4u);
        isp_eval_html_free(html);
    }

    isp_eval_html_images_free(&images);
    isp_eval_html_report_free(&report);
    cleanup_topic();
}

/* ------------------------------------------------------------------------- */

int main(int argc, char **argv)
{
    const char *topic = (argc == 2) ? argv[1] : "";

    if (strcmp(topic, "pixels") == 0) {
        test_pixels();
    } else if (strcmp(topic, "boundaries") == 0) {
        test_boundaries();
    } else if (strcmp(topic, "corrupt") == 0) {
        test_corrupt();
    } else if (strcmp(topic, "missing") == 0) {
        test_missing();
    } else if (strcmp(topic, "paths") == 0) {
        test_paths();
    } else if (strcmp(topic, "limits") == 0) {
        test_limits();
    } else if (strcmp(topic, "api") == 0) {
        test_api();
    } else {
        fprintf(stderr, "usage: %s <pixels|boundaries|corrupt|missing|paths|limits|api>\n",
                (argc > 0 && argv[0] != NULL) ? argv[0] : "test_html_image");
        return 2;
    }

    if (g_failures != 0) {
        fprintf(stderr, "html image test [%s]: %d checks, %d FAILED\n", topic, g_checks, g_failures);
        return 1;
    }
    printf("html image test [%s]: %d checks passed\n", topic, g_checks);
    return 0;
}
