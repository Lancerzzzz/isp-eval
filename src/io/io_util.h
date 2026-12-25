#ifndef ISP_EVAL_IO_UTIL_H
#define ISP_EVAL_IO_UTIL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Parse only decimal digits into a uint32_t (no sign, whitespace or prefix). */
bool io_parse_u32(const char *text, uint32_t *out);

/* Overflow-checked uint64 arithmetic used for frame/file size calculations. */
bool io_mul_u64(uint64_t a, uint64_t b, uint64_t *out);
bool io_add_u64(uint64_t a, uint64_t b, uint64_t *out);

/* Format an unsigned 64-bit value as decimal text into buf (NUL terminated). */
void io_format_u64(uint64_t value, char *buf, size_t cap);

#endif /* ISP_EVAL_IO_UTIL_H */
