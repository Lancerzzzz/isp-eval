#include "io_util.h"

bool io_parse_u32(const char *text, uint32_t *out)
{
    uint64_t value = 0;
    const char *p;

    if (text == NULL || out == NULL || text[0] == '\0') {
        return false;
    }
    for (p = text; *p != '\0'; ++p) {
        uint64_t digit;

        if (*p < '0' || *p > '9') {
            return false;
        }
        digit = (uint64_t)(*p - '0');
        if (value > (UINT32_MAX - digit) / 10u) {
            return false;
        }
        value = value * 10u + digit;
    }
    *out = (uint32_t)value;
    return true;
}

bool io_mul_u64(uint64_t a, uint64_t b, uint64_t *out)
{
    if (out == NULL) {
        return false;
    }
    if (a != 0u && b > UINT64_MAX / a) {
        return false;
    }
    *out = a * b;
    return true;
}

bool io_add_u64(uint64_t a, uint64_t b, uint64_t *out)
{
    if (out == NULL) {
        return false;
    }
    if (b > UINT64_MAX - a) {
        return false;
    }
    *out = a + b;
    return true;
}

void io_format_u64(uint64_t value, char *buf, size_t cap)
{
    char tmp[20];
    size_t n = 0;
    size_t i;

    if (buf == NULL || cap == 0) {
        return;
    }
    if (value == 0u) {
        if (cap > 1) {
            buf[0] = '0';
            buf[1] = '\0';
        } else {
            buf[0] = '\0';
        }
        return;
    }
    while (value > 0u && n < sizeof(tmp)) {
        tmp[n++] = (char)('0' + (int)(value % 10u));
        value /= 10u;
    }
    if (n >= cap) {
        n = cap - 1;
    }
    for (i = 0; i < n; ++i) {
        buf[i] = tmp[i];
    }
    /* tmp holds least-significant digits first; reverse them for output. */
    for (i = 0; i < n / 2; ++i) {
        char t = buf[i];
        buf[i] = buf[n - 1 - i];
        buf[n - 1 - i] = t;
    }
    buf[n] = '\0';
}
