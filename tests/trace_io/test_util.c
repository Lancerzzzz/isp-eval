#include "test_util.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <direct.h>
#include <io.h>
#include <sys/stat.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif

#ifndef ISP_EVAL_TRACE_IO_TEST_TMP
#error "ISP_EVAL_TRACE_IO_TEST_TMP must be defined by CMake"
#endif

const char *test_tmp_base(void)
{
    return ISP_EVAL_TRACE_IO_TEST_TMP;
}

void test_join_path(char *out, size_t cap, const char *base, const char *rel)
{
    size_t blen;
    size_t rlen;

    if (out == NULL || cap == 0) {
        return;
    }
    if (base == NULL || base[0] == '\0') {
        (void)snprintf(out, cap, "%s", rel != NULL ? rel : "");
        return;
    }
    blen = strlen(base);
    rlen = rel != NULL ? strlen(rel) : 0u;
    if (blen + rlen + 2u > cap) {
        out[0] = '\0';
        return;
    }
    memcpy(out, base, blen);
    if (base[blen - 1u] != '/' && base[blen - 1u] != '\\') {
        out[blen++] = '/';
    }
    if (rel != NULL) {
        memcpy(out + blen, rel, rlen + 1u);
    } else {
        out[blen] = '\0';
    }
}

static bool is_dir_path(const char *path)
{
#ifdef _WIN32
    struct _stat st;
    if (_stat(path, &st) != 0) {
        return false;
    }
    return (st.st_mode & _S_IFDIR) != 0;
#else
    struct stat st;
    if (stat(path, &st) != 0) {
        return false;
    }
    return S_ISDIR(st.st_mode);
#endif
}

int test_make_dir(const char *path)
{
    if (is_dir_path(path)) {
        return 0;
    }
#ifdef _WIN32
    return _mkdir(path);
#else
    return mkdir(path, 0777);
#endif
}

static int remove_tree(const char *path)
{
#ifdef _WIN32
    struct _stat st;
    struct _finddata_t fd;
    intptr_t handle;
    char pattern[2048];
    char child[2048];

    if (_stat(path, &st) == 0 && (st.st_mode & _S_IFDIR) == 0) {
        return remove(path);
    }
    if (snprintf(pattern, sizeof(pattern), "%s/*", path) >= (int)sizeof(pattern)) {
        return -1;
    }
    handle = _findfirst(pattern, &fd);
    if (handle != -1) {
        do {
            if (strcmp(fd.name, ".") == 0 || strcmp(fd.name, "..") == 0) {
                continue;
            }
            test_join_path(child, sizeof(child), path, fd.name);
            if ((fd.attrib & _A_SUBDIR) != 0) {
                (void)remove_tree(child);
            } else {
                (void)remove(child);
            }
        } while (_findnext(handle, &fd) == 0);
        _findclose(handle);
    }
    return _rmdir(path);
#else
    DIR *dir;
    struct dirent *entry;

    if (!is_dir_path(path)) {
        return remove(path);
    }
    dir = opendir(path);
    if (dir == NULL) {
        return -1;
    }
    while ((entry = readdir(dir)) != NULL) {
        char child[2048];
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        test_join_path(child, sizeof(child), path, entry->d_name);
        (void)remove_tree(child);
    }
    closedir(dir);
    return rmdir(path);
#endif
}

int test_reset_dir(const char *path)
{
    (void)remove_tree(path);
    return test_make_dir(path);
}

int test_remove_file(const char *path)
{
    return remove(path) == 0 ? 0 : -1;
}

int test_remove_dir(const char *path)
{
    return remove_tree(path);
}

int test_write_bytes(const char *path, const void *data, size_t len)
{
    FILE *fp = fopen(path, "wb");

    if (fp == NULL) {
        return -1;
    }
    if (len > 0u && fwrite(data, 1, len, fp) != len) {
        (void)fclose(fp);
        return -1;
    }
    return fclose(fp) == 0 ? 0 : -1;
}

int test_write_text(const char *path, const char *text)
{
    return test_write_bytes(path, text, text != NULL ? strlen(text) : 0u);
}

long test_read_file(const char *path, char *out, size_t cap)
{
    FILE *fp = fopen(path, "rb");
    size_t used = 0;

    if (fp == NULL) {
        if (out != NULL && cap > 0) {
            out[0] = '\0';
        }
        return -1;
    }
    while (out != NULL && used + 1u < cap) {
        size_t got = fread(out + used, 1, cap - 1u - used, fp);
        if (got == 0) {
            break;
        }
        used += got;
    }
    if (out != NULL && cap > 0) {
        out[used] = '\0';
    }
    (void)fclose(fp);
    return (long)used;
}

bool test_file_exists(const char *path)
{
#ifdef _WIN32
    struct _stat st;
    return _stat(path, &st) == 0 && (st.st_mode & _S_IFMT) == _S_IFREG;
#else
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
#endif
}

bool test_dir_exists(const char *path)
{
    return is_dir_path(path);
}

bool test_getcwd(char *out, size_t cap)
{
    if (out == NULL || cap == 0) {
        return false;
    }
#ifdef _WIN32
    return _getcwd(out, (int)cap) != NULL;
#else
    return getcwd(out, cap) != NULL;
#endif
}

bool test_chdir(const char *path)
{
#ifdef _WIN32
    return _chdir(path) == 0;
#else
    return chdir(path) == 0;
#endif
}

bool test_replace_inplace(char *buf, size_t cap, const char *find, const char *repl)
{
    char *pos = strstr(buf, find);
    size_t prefix;
    size_t flen;
    size_t rlen;
    size_t tail;
    size_t total;
    char *tmp;

    if (pos == NULL) {
        return false;
    }
    prefix = (size_t)(pos - buf);
    flen = strlen(find);
    rlen = strlen(repl);
    tail = strlen(pos + flen);
    total = prefix + rlen + tail + 1u;
    if (total > cap) {
        return false;
    }
    tmp = (char *)malloc(total);
    if (tmp == NULL) {
        return false;
    }
    memcpy(tmp, buf, prefix);
    memcpy(tmp + prefix, repl, rlen);
    memcpy(tmp + prefix + rlen, pos + flen, tail + 1u);
    memcpy(buf, tmp, total);
    free(tmp);
    return true;
}

bool test_append(char *buf, size_t cap, const char *text)
{
    size_t blen = strlen(buf);
    size_t tlen = strlen(text);

    if (blen + tlen + 1u > cap) {
        return false;
    }
    memcpy(buf + blen, text, tlen + 1u);
    return true;
}

char *test_topic_dir(const char *topic)
{
    static char dirs[4][1024];
    static int next = 0;
    char *slot = dirs[next % 4];

    next++;
    test_join_path(slot, 1024, test_tmp_base(), topic);
    return slot;
}
