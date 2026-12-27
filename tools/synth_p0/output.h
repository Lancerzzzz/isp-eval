#ifndef SYNTH_P0_OUTPUT_H
#define SYNTH_P0_OUTPUT_H

#include <stdbool.h>
#include <stdio.h>

#define P0_PATH_CAP 1024u

bool p0_join(char dst[P0_PATH_CAP], const char *dir, const char *leaf);
bool p0_empty_directory(const char *path);
bool p0_make_directory(const char *path);
FILE *p0_create_file(const char *path);

#endif
