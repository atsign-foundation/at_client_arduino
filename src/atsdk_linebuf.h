/**
 * @file atsdk_linebuf.h
 * @brief The buffer a TLS socket reads at-protocol lines into
 *
 * Holds the bytes a connection has delivered until they make a whole line.
 * Its first block is allocated once and kept for the connection's life, so
 * reading an ordinary line never allocates. A line that does not fit is held
 * in a second, larger block, which grows a step at a time up to a limit and
 * is freed once the line has been handed out.
 *
 * A line longer than the limit cannot be handed out. It is dropped as it
 * arrives, up to and including its terminator, and reported with its length:
 * the stream stays in step with the peer, and the length says what limit the
 * line would have needed.
 *
 * No Arduino or network code here, so it is tested on the host.
 */

#ifndef ATSDK_LINEBUF_H
#define ATSDK_LINEBUF_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

// The size the buffer starts at and returns to. Nearly every at-protocol
// line fits: a ping notification is about 1.1 KB.
#ifndef ATSDK_LINEBUF_INITIAL_SIZE
#define ATSDK_LINEBUF_INITIAL_SIZE (4 * 1024)
#endif

// The longest line a connection accepts, terminator included.
// NOTE this follows the cryptography in use and will need raising as that
// changes. A NoPorts session request signed with an ML-DSA-65 enrollment key
// is about 9 KB (measured, December 2026), where one signed with RSA-2048
// fits in 4 KB. A build can set it with -DATSDK_LINEBUF_MAX_SIZE=<bytes>.
#ifndef ATSDK_LINEBUF_MAX_SIZE
#define ATSDK_LINEBUF_MAX_SIZE (32 * 1024)
#endif

#if ATSDK_LINEBUF_INITIAL_SIZE < 1
#error "ATSDK_LINEBUF_INITIAL_SIZE must be at least 1"
#endif
#if ATSDK_LINEBUF_MAX_SIZE < ATSDK_LINEBUF_INITIAL_SIZE
#error "ATSDK_LINEBUF_MAX_SIZE must not be less than ATSDK_LINEBUF_INITIAL_SIZE"
#endif

struct atsdk_linebuf {
  unsigned char *base; // the first block, NULL until atsdk_linebuf_init; never moved or resized
  unsigned char *buf;  // where the bytes are held: base, or a larger block while a long line needs it
  size_t cap;          // bytes allocated at buf
  size_t len;         // bytes held, from the start of buf
  size_t scanned;     // bytes of len already searched for a terminator
  size_t dropped;     // bytes dropped so far of a line too long to hold
  int dropping;       // whether such a line is still arriving
  int alloc_failed;   // whether that line was dropped for want of memory, not for its length
  int until;          // the terminator scanned was searched for, or -1 before any search
};

enum atsdk_linebuf_result {
  ATSDK_LINEBUF_MORE = 0,    // no whole line yet: read more from the connection
  ATSDK_LINEBUF_LINE = 1,    // a whole line is at the start of the buffer
  ATSDK_LINEBUF_DROPPED = 2, // a line too long to hold has ended and is gone
};

/**
 * @brief Allocates the buffer at its initial size. Does nothing if it is
 * already allocated.
 * @return 0 on success, non-zero if the allocation failed
 */
int atsdk_linebuf_init(struct atsdk_linebuf *lb);

/** @brief Frees the buffer. Safe on a buffer that was never allocated. */
void atsdk_linebuf_free(struct atsdk_linebuf *lb);

/**
 * @brief Forgets everything held, for a connection that has closed or is
 * about to be opened, and frees the larger block if there is one.
 */
void atsdk_linebuf_clear(struct atsdk_linebuf *lb);

/**
 * @brief Looks for the next whole line.
 *
 * @param until the terminator
 * @param len for ATSDK_LINEBUF_LINE, the line's length with its terminator;
 * for ATSDK_LINEBUF_DROPPED, the dropped line's length with its terminator
 * @param for_memory for ATSDK_LINEBUF_DROPPED, set non-zero if the line was
 * dropped because the buffer could not be grown, rather than for its length.
 * May be NULL.
 */
enum atsdk_linebuf_result atsdk_linebuf_next(struct atsdk_linebuf *lb, char until, size_t *len, int *for_memory);

/**
 * @brief Where to put bytes read from the connection, and how many fit.
 *
 * Grows the buffer when it is full, by ATSDK_LINEBUF_INITIAL_SIZE at a time.
 * At the limit, or if there is no memory to grow, what is held is dropped
 * and the rest of that line is dropped as it arrives.
 * Call only after atsdk_linebuf_next has returned ATSDK_LINEBUF_MORE.
 *
 * @param room set to the number of bytes that may be written, never 0
 * @return where to write them
 */
unsigned char *atsdk_linebuf_room(struct atsdk_linebuf *lb, size_t *room);

/** @brief Records that n bytes were written where atsdk_linebuf_room said. */
void atsdk_linebuf_added(struct atsdk_linebuf *lb, size_t n);

/**
 * @brief Removes the line atsdk_linebuf_next found, keeping what followed
 * it, and frees the larger block once what is left fits the first.
 */
void atsdk_linebuf_consume(struct atsdk_linebuf *lb, size_t line_len);

#ifdef __cplusplus
}
#endif

#endif // ATSDK_LINEBUF_H
