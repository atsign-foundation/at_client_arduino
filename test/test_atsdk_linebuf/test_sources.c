/*
 * test_sources.c — compiled as C (not C++) so that C-only constructs work.
 * PlatformIO compiles all files in a test directory into one binary.
 */
#include "test_config.h"
#include <stdlib.h>

int test_realloc_fails = 0;

void *test_realloc(void *ptr, size_t size) {
  // Shrinking always works, as it does on the device; only growing can fail.
  if (test_realloc_fails && size > ATSDK_LINEBUF_INITIAL_SIZE) {
    return NULL;
  }
  return realloc(ptr, size);
}

#include "../../src/atsdk_linebuf.c"
