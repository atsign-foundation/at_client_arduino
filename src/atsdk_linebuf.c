#include "atsdk_linebuf.h"
#include <stdlib.h>
#include <string.h>

// The allocator for the larger block, so that a test can make growing fail.
#ifndef ATSDK_LINEBUF_REALLOC
#define ATSDK_LINEBUF_REALLOC realloc
#endif

int atsdk_linebuf_init(struct atsdk_linebuf *lb) {
  if (lb->base != NULL) {
    return 0;
  }
  memset(lb, 0, sizeof(*lb));
  lb->base = (unsigned char *)malloc((size_t)ATSDK_LINEBUF_INITIAL_SIZE);
  if (lb->base == NULL) {
    return 1;
  }
  lb->buf = lb->base;
  lb->cap = ATSDK_LINEBUF_INITIAL_SIZE;
  lb->until = -1;
  return 0;
}

void atsdk_linebuf_free(struct atsdk_linebuf *lb) {
  if (lb->buf != lb->base) {
    free(lb->buf);
  }
  free(lb->base);
  memset(lb, 0, sizeof(*lb));
}

// Goes back to the first block once what is held fits it. Nothing is
// allocated, so this cannot fail.
static void release_larger_block(struct atsdk_linebuf *lb) {
  if (lb->buf == lb->base || lb->len > ATSDK_LINEBUF_INITIAL_SIZE) {
    return;
  }
  memcpy(lb->base, lb->buf, lb->len);
  free(lb->buf);
  lb->buf = lb->base;
  lb->cap = ATSDK_LINEBUF_INITIAL_SIZE;
}

void atsdk_linebuf_clear(struct atsdk_linebuf *lb) {
  lb->len = 0;
  lb->scanned = 0;
  lb->dropped = 0;
  lb->dropping = 0;
  lb->alloc_failed = 0;
  lb->until = -1;
  release_larger_block(lb);
}

enum atsdk_linebuf_result atsdk_linebuf_next(struct atsdk_linebuf *lb, char until, size_t *len, int *for_memory) {
  if (lb->until != (unsigned char)until) {
    // What was searched for another terminator has not been searched for
    // this one.
    lb->scanned = 0;
    lb->until = (unsigned char)until;
  }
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

// Makes room for more of a line that has filled the buffer.
// NOTE it grows by a step, not by doubling: on a device with little memory
// the largest block that can be had decides how long a line can be read, and
// doubling asks for 16 KB to hold a line of 9.
static int grow(struct atsdk_linebuf *lb) {
  if (lb->cap >= ATSDK_LINEBUF_MAX_SIZE) {
    return 1;
  }
  size_t larger_cap = lb->cap + ATSDK_LINEBUF_INITIAL_SIZE;
  if (larger_cap > ATSDK_LINEBUF_MAX_SIZE) {
    larger_cap = ATSDK_LINEBUF_MAX_SIZE;
  }
  // The first block stays where it is: the line moves out of it into a
  // block of its own, and only that block is ever resized.
  unsigned char *larger =
      (unsigned char *)ATSDK_LINEBUF_REALLOC(lb->buf == lb->base ? NULL : lb->buf, larger_cap);
  if (larger == NULL) {
    lb->alloc_failed = 1;
    return 1;
  }
  if (lb->buf == lb->base) {
    memcpy(larger, lb->base, lb->len);
  }
  lb->buf = larger;
  lb->cap = larger_cap;
  return 0;
}

unsigned char *atsdk_linebuf_room(struct atsdk_linebuf *lb, size_t *room) {
  if (lb->len == lb->cap && grow(lb) != 0) {
    // The line can't be held: drop what has arrived of it, and the rest as
    // it comes. Its terminator is where the stream is back in step.
    lb->dropping = 1;
    lb->dropped += lb->len;
    lb->len = 0;
    lb->scanned = 0;
    release_larger_block(lb);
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
  release_larger_block(lb);
}
