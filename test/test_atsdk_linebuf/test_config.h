// Small sizes, so that the tests can fill the buffer, and an allocator the
// tests can make fail. Included before atsdk_linebuf.h in both test files.
#ifndef TEST_ATSDK_LINEBUF_CONFIG_H
#define TEST_ATSDK_LINEBUF_CONFIG_H
#include <stddef.h>
#define ATSDK_LINEBUF_INITIAL_SIZE 8
#define ATSDK_LINEBUF_MAX_SIZE 32
#define ATSDK_LINEBUF_REALLOC test_realloc
#ifdef __cplusplus
extern "C" {
#endif
extern size_t test_realloc_fails_above; // an allocation larger than this fails; 0 for none
void *test_realloc(void *ptr, size_t size);
#ifdef __cplusplus
}
#endif
#endif
