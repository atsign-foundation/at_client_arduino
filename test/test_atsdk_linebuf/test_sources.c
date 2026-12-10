/*
 * test_sources.c — compiled as C (not C++) so that C-only constructs work.
 * PlatformIO compiles all files in a test directory into one binary.
 */
#include "test_config.h"
#include <stdlib.h>

size_t test_realloc_fails_above = 0;

void *test_realloc(void *ptr, size_t size) {
  if (test_realloc_fails_above != 0 && size > test_realloc_fails_above) {
    return NULL;
  }
  return realloc(ptr, size);
}

#include "../../src/atsdk_linebuf.c"
