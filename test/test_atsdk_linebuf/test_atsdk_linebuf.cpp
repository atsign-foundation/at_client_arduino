/**
 * test_atsdk_linebuf.cpp
 *
 * Unity tests for the buffer atsdk_socket.cpp reads at-protocol lines into.
 * The buffer here starts at 8 bytes and may grow to 32 (test_config.h).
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

void setUp() {
  memset(&lb, 0, sizeof(lb));
  test_realloc_fails = 0;
  TEST_ASSERT_EQUAL_INT(0, atsdk_linebuf_init(&lb));
}

void tearDown() { atsdk_linebuf_free(&lb); }

struct Event {
  enum atsdk_linebuf_result what;
  std::string line; // for a line
  size_t len;       // for a dropped line
  int for_memory;   // for a dropped line
};

// Feeds a stream to the buffer the way the socket's read loop does, at most
// `chunk` bytes at a time, and returns the lines and drops in order.
static std::vector<Event> feed(const std::string &stream, size_t chunk) {
  std::vector<Event> events;
  size_t sent = 0;
  for (;;) {
    size_t len = 0;
    int for_memory = 0;
    enum atsdk_linebuf_result found = atsdk_linebuf_next(&lb, '\n', &len, &for_memory);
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
  TEST_ASSERT_EQUAL_INT(ATSDK_LINEBUF_INITIAL_SIZE, (int)lb.cap);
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

/* ── A line longer than the first size is returned whole, and the buffer
      goes back to its first size afterwards ─────────────────────────────── */
void test_long_line_grows_then_shrinks() {
  const std::string line = line_of(20, 'x');
  for (size_t chunk = 1; chunk <= 33; chunk += 4) {
    std::vector<Event> events = feed(line, chunk);
    TEST_ASSERT_EQUAL_INT(1, (int)events.size());
    TEST_ASSERT_EQUAL_INT(ATSDK_LINEBUF_LINE, events[0].what);
    TEST_ASSERT_EQUAL_STRING(line.c_str(), events[0].line.c_str());
    TEST_ASSERT_EQUAL_INT(ATSDK_LINEBUF_INITIAL_SIZE, (int)lb.cap);
  }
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
      TEST_ASSERT_EQUAL_INT(ATSDK_LINEBUF_INITIAL_SIZE, (int)lb.cap);
    }
  }
}

/* ── A line the buffer has no memory to grow for is dropped, said to be
      for memory, and the buffer still reads the lines after it ──────────── */
void test_line_dropped_when_growing_fails() {
  test_realloc_fails = 1;
  const std::string stream = line_of(20, 'x') + "next\n";
  std::vector<Event> events = feed(stream, 7);
  TEST_ASSERT_EQUAL_INT(2, (int)events.size());
  TEST_ASSERT_EQUAL_INT(ATSDK_LINEBUF_DROPPED, events[0].what);
  TEST_ASSERT_EQUAL_INT(20, (int)events[0].len);
  TEST_ASSERT_EQUAL_INT(1, events[0].for_memory);
  TEST_ASSERT_EQUAL_STRING("next\n", events[1].line.c_str());

  // and once memory is back, the same line is read
  test_realloc_fails = 0;
  events = feed(line_of(20, 'y'), 7);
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
  RUN_TEST(test_line_of_exactly_the_limit);
  RUN_TEST(test_line_over_the_limit_is_dropped_and_the_next_is_kept);
  RUN_TEST(test_line_dropped_when_growing_fails);
  RUN_TEST(test_clear_forgets_a_line_being_dropped);
  RUN_TEST(test_clear_and_free_without_a_buffer);
  return UNITY_END();
}
