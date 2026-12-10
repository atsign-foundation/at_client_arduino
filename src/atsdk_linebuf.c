#include "atsdk_linebuf.h"
#include <stdlib.h>
#include <string.h>

// The allocator, so that a test can make growing fail.
#ifndef ATSDK_LINEBUF_REALLOC
#define ATSDK_LINEBUF_REALLOC realloc
#endif

int atsdk_linebuf_init(struct atsdk_linebuf *lb) {
  if (lb->buf != NULL) {
    return 0;
  }
  lb->buf = (unsigned char *)malloc(ATSDK_LINEBUF_INITIAL_SIZE);
  if (lb->buf == NULL) {
    return 1;
  }
  lb->cap = ATSDK_LINEBUF_INITIAL_SIZE;
  lb->len = 0;
  lb->scanned = 0;
  lb->dropped = 0;
  lb->dropping = 0;
  lb->alloc_failed = 0;
  return 0;
}

void atsdk_linebuf_free(struct atsdk_linebuf *lb) {
  free(lb->buf);
  memset(lb, 0, sizeof(*lb));
}

static void shrink(struct atsdk_linebuf *lb) {
  if (lb->buf == NULL || lb->cap <= ATSDK_LINEBUF_INITIAL_SIZE || lb->len > ATSDK_LINEBUF_INITIAL_SIZE) {
    return;
  }
  unsigned char *smaller = (unsigned char *)ATSDK_LINEBUF_REALLOC(lb->buf, ATSDK_LINEBUF_INITIAL_SIZE);
  if (smaller == NULL) {
    return; // the larger buffer is still good, and the next shrink may work
  }
  lb->buf = smaller;
  lb->cap = ATSDK_LINEBUF_INITIAL_SIZE;
}

void atsdk_linebuf_clear(struct atsdk_linebuf *lb) {
  lb->len = 0;
  lb->scanned = 0;
  lb->dropped = 0;
  lb->dropping = 0;
  lb->alloc_failed = 0;
  shrink(lb);
}

enum atsdk_linebuf_result atsdk_linebuf_next(struct atsdk_linebuf *lb, char until, size_t *len, int *for_memory) {
  for (; lb->scanned < lb->len; lb->scanned++) {
    if ((char)lb->buf[lb->scanned] != until) {
      continue;
    }
    const size_t line_len = lb->scanned + 1;
    if (!lb->dropping) {
      *len = line_len;
      return ATSDK_LINEBUF_LINE;
    }
    // The end of a line that was being dropped: drop it too, and keep what
    // follows, which is the start of the next line.
    *len = lb->dropped + line_len;
    if (for_memory != NULL) {
      *for_memory = lb->alloc_failed;
    }
    lb->dropped = 0;
    lb->dropping = 0;
    lb->alloc_failed = 0;
    atsdk_linebuf_consume(lb, line_len);
    return ATSDK_LINEBUF_DROPPED;
  }
  if (lb->dropping) {
    lb->dropped += lb->len;
    lb->len = 0;
    lb->scanned = 0;
  }
  return ATSDK_LINEBUF_MORE;
}

unsigned char *atsdk_linebuf_room(struct atsdk_linebuf *lb, size_t *room) {
  if (lb->len == lb->cap) {
    // Full, with no terminator in it. Double it, up to the limit.
    unsigned char *larger = NULL;
    size_t larger_cap = lb->cap;
    if (lb->cap < ATSDK_LINEBUF_MAX_SIZE) {
      larger_cap = lb->cap * 2 < ATSDK_LINEBUF_MAX_SIZE ? lb->cap * 2 : ATSDK_LINEBUF_MAX_SIZE;
      larger = (unsigned char *)ATSDK_LINEBUF_REALLOC(lb->buf, larger_cap);
      if (larger == NULL) {
        lb->alloc_failed = 1;
      }
    }
    if (larger != NULL) {
      lb->buf = larger;
      lb->cap = larger_cap;
    } else {
      // The line can't be held: drop what has arrived of it, and the rest as
      // it comes. Its terminator is where the stream is back in step.
      lb->dropping = 1;
      lb->dropped += lb->len;
      lb->len = 0;
      lb->scanned = 0;
      shrink(lb);
    }
  }
  *room = lb->cap - lb->len;
  return lb->buf + lb->len;
}

void atsdk_linebuf_added(struct atsdk_linebuf *lb, size_t n) { lb->len += n; }

void atsdk_linebuf_consume(struct atsdk_linebuf *lb, size_t line_len) {
  const size_t left = lb->len - line_len;
  if (left > 0) {
    memmove(lb->buf, lb->buf + line_len, left);
  }
  lb->len = left;
  lb->scanned = 0;
  shrink(lb);
}
