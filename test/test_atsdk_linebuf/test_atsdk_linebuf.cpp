/**
 * test_atsdk_linebuf.cpp
 *
 * Unity tests for the buffer atsdk_socket.cpp reads at-protocol lines into.
 * The buffer here starts at 8 bytes and may grow to 32, 8 at a time
 * (test_config.h).
 */

#include "test_config.h"

#include <unity.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

extern "C" {
#include "atsdk_linebuf.h"
}

static struct atsdk_linebuf lb;
static unsigned char *first_block;

void setUp() {
  memset(&lb, 0, sizeof(lb));
  test_realloc_fails_above = 0;
  TEST_ASSERT_EQUAL_INT(0, atsdk_linebuf_init(&lb));
  first_block = lb.base;
}

// After every test the buffer is back in the block it was first given: no
// line, however it ended, leaves the larger block behind or moves the first.
void tearDown() {
  atsdk_linebuf_clear(&lb);
  TEST_ASSERT_EQUAL_PTR(first_block, lb.base);
  TEST_ASSERT_EQUAL_PTR(first_block, lb.buf);
  TEST_ASSERT_EQUAL_INT(ATSDK_LINEBUF_INITIAL_SIZE, (int)lb.cap);
  atsdk_linebuf_free(&lb);
}

struct Event {
  enum atsdk_linebuf_result what;
  std::string line; // for a line
  size_t len;       // for a dropped line
  int for_memory;   // for a dropped line
};

// Feeds a stream to the buffer the way the socket's read loop does, at most
// `chunk` bytes at a time, and returns the lines and drops in order.
static std::vector<Event> feed(const std::string &stream, size_t chunk, char until = '\n') {
  std::vector<Event> events;
  size_t sent = 0;
  for (;;) {
    size_t len = 0;
    int for_memory = 0;
    enum atsdk_linebuf_result found = atsdk_linebuf_next(&lb, until, &len, &for_memory);
    if (found == ATSDK_LINEBUF_LINE) {
      events.push_back({found, std::string((const char *)lb.buf, len), len, 0});
      atsdk_linebuf_consume(&lb, len);
      continue;
    }
    if (found == ATSDK_LINEBUF_DROPPED) {
      events.push_back({found, "", len, for_memory});
      continue;
    }
    if (sent == stream.size()) {
      return events;
    }
    size_t room = 0;
    unsigned char *dst = atsdk_linebuf_room(&lb, &room);
    TEST_ASSERT_TRUE(room > 0);
    size_t n = stream.size() - sent;
    if (n > chunk) n = chunk;
    if (n > room) n = room;
    memcpy(dst, stream.data() + sent, n);
    atsdk_linebuf_added(&lb, n);
    sent += n;
  }
}

static std::string line_of(size_t len_with_terminator, char fill) {
  return std::string(len_with_terminator - 1, fill) + "\n";
}

/* ── A line that fits is returned, and the buffer stays at its first size ── */
void test_short_line() {
  std::vector<Event> events = feed("abc\n", 64);
  TEST_ASSERT_EQUAL_INT(1, (int)events.size());
  TEST_ASSERT_EQUAL_STRING("abc\n", events[0].line.c_str());
  TEST_ASSERT_EQUAL_PTR(first_block, lb.buf);
}

/* ── Two lines that arrive together are returned one at a time ──────────── */
void test_two_lines_in_one_chunk() {
  std::vector<Event> events = feed("ab\ncd\n", 64);
  TEST_ASSERT_EQUAL_INT(2, (int)events.size());
  TEST_ASSERT_EQUAL_STRING("ab\n", events[0].line.c_str());
  TEST_ASSERT_EQUAL_STRING("cd\n", events[1].line.c_str());
}

/* ── The start of a line is kept until the rest of it arrives ───────────── */
void test_partial_line_is_kept() {
  TEST_ASSERT_EQUAL_INT(0, (int)feed("ab", 64).size());
  std::vector<Event> events = feed("c\n", 64);
  TEST_ASSERT_EQUAL_INT(1, (int)events.size());
  TEST_ASSERT_EQUAL_STRING("abc\n", events[0].line.c_str());
}

/* ── A line longer than the first block is returned whole, and the buffer
      goes back to its first block afterwards ────────────────────────────── */
void test_long_line_grows_then_shrinks() {
  const std::string line = line_of(20, 'x');
  for (size_t chunk = 1; chunk <= 33; chunk += 4) {
    std::vector<Event> events = feed(line, chunk);
    TEST_ASSERT_EQUAL_INT(1, (int)events.size());
    TEST_ASSERT_EQUAL_INT(ATSDK_LINEBUF_LINE, events[0].what);
    TEST_ASSERT_EQUAL_STRING(line.c_str(), events[0].line.c_str());
    TEST_ASSERT_EQUAL_PTR(first_block, lb.buf);
  }
}

/* ── The buffer grows a step at a time: a line of 20 is read where the
      largest block to be had is 24, which doubling (8, 16, 32) would not ── */
void test_grows_by_a_step_not_by_doubling() {
  test_realloc_fails_above = 24;
  const std::string line = line_of(20, 'x');
  std::vector<Event> events = feed(line, 3);
  TEST_ASSERT_EQUAL_INT(1, (int)events.size());
  TEST_ASSERT_EQUAL_INT(ATSDK_LINEBUF_LINE, events[0].what);
  TEST_ASSERT_EQUAL_STRING(line.c_str(), events[0].line.c_str());
}

/* ── What follows a long line in the same bytes is kept when the buffer
      goes back to its first block ───────────────────────────────────────── */
void test_bytes_after_a_long_line_are_kept() {
  const std::string stream = line_of(30, 'x') + "ab";
  std::vector<Event> events = feed(stream, 64);
  TEST_ASSERT_EQUAL_INT(1, (int)events.size());
  TEST_ASSERT_EQUAL_PTR(first_block, lb.buf);
  events = feed("c\n", 64);
  TEST_ASSERT_EQUAL_INT(1, (int)events.size());
  TEST_ASSERT_EQUAL_STRING("abc\n", events[0].line.c_str());
}

/* ── Bytes searched for one terminator are searched again for another:
      the socket reads to '\n' and to '@' on the same connection ─────────── */
void test_a_different_terminator_searches_from_the_start() {
  TEST_ASSERT_EQUAL_INT(0, (int)feed("ab@cd", 64, '\n').size());
  std::vector<Event> events = feed("", 64, '@');
  TEST_ASSERT_EQUAL_INT(1, (int)events.size());
  TEST_ASSERT_EQUAL_STRING("ab@", events[0].line.c_str());
  events = feed("\n", 64, '\n');
  TEST_ASSERT_EQUAL_INT(1, (int)events.size());
  TEST_ASSERT_EQUAL_STRING("cd\n", events[0].line.c_str());
}

/* ── A line of exactly the limit is returned ────────────────────────────── */
void test_line_of_exactly_the_limit() {
  const std::string line = line_of(ATSDK_LINEBUF_MAX_SIZE, 'x');
  std::vector<Event> events = feed(line, 5);
  TEST_ASSERT_EQUAL_INT(1, (int)events.size());
  TEST_ASSERT_EQUAL_INT(ATSDK_LINEBUF_LINE, events[0].what);
  TEST_ASSERT_EQUAL_STRING(line.c_str(), events[0].line.c_str());
}

/* ── A line one byte over the limit is dropped and its length reported,
      and the line after it is returned intact, however they arrive ──────── */
void test_line_over_the_limit_is_dropped_and_the_next_is_kept() {
  for (size_t over = 1; over <= 70; over += 23) {
    const size_t long_len = ATSDK_LINEBUF_MAX_SIZE + over;
    const std::string stream = line_of(long_len, 'x') + "next\n";
    for (size_t chunk = 1; chunk <= 40; chunk += 3) {
      std::vector<Event> events = feed(stream, chunk);
      TEST_ASSERT_EQUAL_INT(2, (int)events.size());
      TEST_ASSERT_EQUAL_INT(ATSDK_LINEBUF_DROPPED, events[0].what);
      TEST_ASSERT_EQUAL_INT((int)long_len, (int)events[0].len);
      TEST_ASSERT_EQUAL_INT(0, events[0].for_memory);
      TEST_ASSERT_EQUAL_INT(ATSDK_LINEBUF_LINE, events[1].what);
      TEST_ASSERT_EQUAL_STRING("next\n", events[1].line.c_str());
      TEST_ASSERT_EQUAL_PTR(first_block, lb.buf);
    }
  }
}

/* ── Two lines over the limit, one after the other, are each dropped with
      their own length ───────────────────────────────────────────────────── */
void test_two_lines_over_the_limit_in_a_row() {
  const std::string stream = line_of(40, 'x') + line_of(57, 'y') + "next\n";
  for (size_t chunk = 1; chunk <= 64; chunk += 7) {
    std::vector<Event> events = feed(stream, chunk);
    TEST_ASSERT_EQUAL_INT(3, (int)events.size());
    TEST_ASSERT_EQUAL_INT(ATSDK_LINEBUF_DROPPED, events[0].what);
    TEST_ASSERT_EQUAL_INT(40, (int)events[0].len);
    TEST_ASSERT_EQUAL_INT(ATSDK_LINEBUF_DROPPED, events[1].what);
    TEST_ASSERT_EQUAL_INT(57, (int)events[1].len);
    TEST_ASSERT_EQUAL_STRING("next\n", events[2].line.c_str());
  }
}

/* ── A line the buffer has no memory to grow for is dropped, said to be
      for memory, and the buffer still reads the lines after it ──────────── */
void test_line_dropped_when_growing_fails() {
  // at the first step, and at a later one, when a larger block is held
  for (size_t largest = ATSDK_LINEBUF_INITIAL_SIZE; largest <= 16; largest += 8) {
    test_realloc_fails_above = largest;
    const std::string stream = line_of(20, 'x') + "next\n";
    std::vector<Event> events = feed(stream, 7);
    TEST_ASSERT_EQUAL_INT(2, (int)events.size());
    TEST_ASSERT_EQUAL_INT(ATSDK_LINEBUF_DROPPED, events[0].what);
    TEST_ASSERT_EQUAL_INT(20, (int)events[0].len);
    TEST_ASSERT_EQUAL_INT(1, events[0].for_memory);
    TEST_ASSERT_EQUAL_STRING("next\n", events[1].line.c_str());
    TEST_ASSERT_EQUAL_PTR(first_block, lb.buf);
  }

  // and once memory is back, the same line is read
  test_realloc_fails_above = 0;
  std::vector<Event> events = feed(line_of(20, 'y'), 7);
  TEST_ASSERT_EQUAL_INT(1, (int)events.size());
  TEST_ASSERT_EQUAL_INT(ATSDK_LINEBUF_LINE, events[0].what);
}

/* ── Clearing in the middle of a dropped line forgets it: what arrives
      next is a new connection's first line ─────────────────────────────── */
void test_clear_forgets_a_line_being_dropped() {
  TEST_ASSERT_EQUAL_INT(0, (int)feed(std::string(50, 'x'), 9).size());
  TEST_ASSERT_TRUE(lb.dropping);
  atsdk_linebuf_clear(&lb);
  std::vector<Event> events = feed("new\n", 9);
  TEST_ASSERT_EQUAL_INT(1, (int)events.size());
  TEST_ASSERT_EQUAL_INT(ATSDK_LINEBUF_LINE, events[0].what);
  TEST_ASSERT_EQUAL_STRING("new\n", events[0].line.c_str());
}

/* ── Clearing a buffer that was never allocated, and freeing one twice,
      are safe: the socket does both on its error paths ──────────────────── */
void test_clear_and_free_without_a_buffer() {
  struct atsdk_linebuf none;
  memset(&none, 0, sizeof(none));
  atsdk_linebuf_clear(&none);
  atsdk_linebuf_free(&none);
  atsdk_linebuf_free(&none);
  TEST_ASSERT_NULL(none.buf);
}

int main() {
  UNITY_BEGIN();
  RUN_TEST(test_short_line);
  RUN_TEST(test_two_lines_in_one_chunk);
  RUN_TEST(test_partial_line_is_kept);
  RUN_TEST(test_long_line_grows_then_shrinks);
  RUN_TEST(test_grows_by_a_step_not_by_doubling);
  RUN_TEST(test_bytes_after_a_long_line_are_kept);
  RUN_TEST(test_a_different_terminator_searches_from_the_start);
  RUN_TEST(test_line_of_exactly_the_limit);
  RUN_TEST(test_line_over_the_limit_is_dropped_and_the_next_is_kept);
  RUN_TEST(test_two_lines_over_the_limit_in_a_row);
  RUN_TEST(test_line_dropped_when_growing_fails);
  RUN_TEST(test_clear_forgets_a_line_being_dropped);
  RUN_TEST(test_clear_and_free_without_a_buffer);
  return UNITY_END();
}
