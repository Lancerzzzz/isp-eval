#include "output.h"

#include <errno.h>
#include <stdint.h>
#include <string.h>

#if defined(_WIN32)
#include <direct.h>
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#else
#include <dirent.h>
#include <sys/stat.h>
#endif

bool p0_join(char dst[P0_PATH_CAP], const char *dir, const char *leaf)
{
    size_t len = strlen(dir);
    bool slash = len != 0u && dir[len - 1u] == '/';
    int n;

#if defined(_WIN32)
    slash = slash || (len != 0u && dir[len - 1u] == '\\');
#endif
    n = snprintf(dst, P0_PATH_CAP, "%s%s%s", dir, slash ? "" : "/", leaf);
    return len != 0u && n >= 0 && (size_t)n < P0_PATH_CAP;
}

static bool dot_entry(const char *name)
{
    return strcmp(name, ".") == 0 || strcmp(name, "..") == 0;
}

bool p0_empty_directory(const char *path)
{
#if defined(_WIN32)
    struct _stat info;
    struct _finddata_t entry;
    char pattern[P0_PATH_CAP];
    intptr_t scan;
    bool empty = true;

    if (_stat(path, &info) != 0 || (info.st_mode & _S_IFMT) != _S_IFDIR || !p0_join(pattern, path, "*")) {
        return false;
    }
    scan = _findfirst(pattern, &entry);
    if (scan == -1) {
        return errno == ENOENT;
    }
    do {
        if (!dot_entry(entry.name)) {
            empty = false;
            break;
        }
    } while (_findnext(scan, &entry) == 0);
    empty = empty && errno == ENOENT;
    return _findclose(scan) == 0 && empty;
#else
    DIR *dir = opendir(path);
    struct dirent *entry;
    bool empty = true;

    if (dir == NULL) {
        return false;
    }
    while (true) {
        errno = 0;
        entry = readdir(dir);
        if (entry == NULL) {
            empty = errno == 0;
            break;
        }
        if (!dot_entry(entry->d_name)) {
            empty = false;
            break;
        }
    }
    return closedir(dir) == 0 && empty;
#endif
}

bool p0_make_directory(const char *path)
{
#if defined(_WIN32)
    return _mkdir(path) == 0;
#else
    return mkdir(path, 0755) == 0;
#endif
}

FILE *p0_create_file(const char *path)
{
#if defined(_WIN32)
    /* Older Windows CRTs used by MinGW do not implement fopen's C11 x mode. */
    int fd = _open(path, _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY, _S_IREAD | _S_IWRITE);
    FILE *file;

    if (fd < 0) {
        return NULL;
    }
    file = _fdopen(fd, "wb");
    if (file == NULL) {
        (void)_close(fd);
    }
    return file;
#else
    return fopen(path, "wbx");
#endif
}
