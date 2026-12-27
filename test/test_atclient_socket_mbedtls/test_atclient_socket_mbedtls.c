/**
 * test_atclient_socket_mbedtls.c
 *
 * The mbedTLS socket, which a host build of this library uses (a device uses
 * atsdk_socket.cpp): how it reads one line from an atServer, in particular a
 * line longer than it is willing to hold, and how a write ends when it fails
 * for good.
 *
 * Port of at_c's test_socket_read_line.c and test_tls_socket_write.c. For
 * the line reader the connection is a script of bytes and of read results,
 * so no socket is opened.
 */

#define _POSIX_C_SOURCE 200809L // alarm

#include <unity.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "atclient/constants.h"
#include "atclient/socket.h"
#include "atclient/socket_read_line.h"
#include "atlogger/atlogger.h"

void setUp() {}
void tearDown() {}

static void check(const char *what, int ok) { TEST_ASSERT_TRUE_MESSAGE(ok, what); }

#define MAX_LEN 10000 // more than two of the reader's 4096 byte blocks, and not a whole number of them
#define TIMED_OUT -77 // what the script's read fails with when it runs out of bytes

struct script {
  const unsigned char *bytes;
  size_t len;
  size_t pos;
  size_t retry_every; // every nth read finds nothing yet, as a TLS read can
  size_t reads;
};

static int script_read_byte(void *ctx, unsigned char *byte) {
  struct script *s = ctx;
  s->reads++;
  if (s->retry_every != 0 && s->reads % s->retry_every == 0) {
    return 0;
  }
  if (s->pos == s->len) {
    return TIMED_OUT;
  }
  *byte = s->bytes[s->pos++];
  return 1;
}

// |n| bytes: n - 1 of filler, then a newline
static unsigned char *line_of(size_t n, unsigned char filler) {
  unsigned char *line = malloc(n);
  if (line == NULL) {
    abort();
  }
  memset(line, filler, n - 1);
  line[n - 1] = '\n';
  return line;
}

// Reads one line and checks it is exactly |want|
static void expect_line(const char *what, struct script *s, const unsigned char *want, size_t want_len) {
  unsigned char *value = NULL;
  size_t value_len = 0;
  int ret = atclient_socket_read_line(script_read_byte, s, '\n', MAX_LEN, &value, &value_len);
  check(what, ret == 0 && value != NULL && value_len == want_len && memcmp(value, want, want_len) == 0);
  free(value);
}

static void lines_come_back_whole_and_in_order(void) {
  const char *text = "data:one\n\ndata:three\n@";
  struct script s = {(const unsigned char *)text, strlen(text), 0, 3, 0};
  expect_line("The first line comes back with its newline", &s, (const unsigned char *)"data:one\n", 9);
  expect_line("An empty line is a line", &s, (const unsigned char *)"\n", 1);
  expect_line("The third line starts where the second ended", &s, (const unsigned char *)"data:three\n", 11);

  unsigned char *value = NULL;
  size_t value_len = 0;
  int ret = atclient_socket_read_line(script_read_byte, &s, '@', MAX_LEN, &value, &value_len);
  check("A read can end at a character other than a newline", ret == 0 && value_len == 1 && value[0] == '@');
  free(value);
}

static void lengths_around_the_block_size_and_the_limit(void) {
  const size_t lengths[] = {1, 2, 4095, 4096, 4097, 8192, 8193, MAX_LEN - 1, MAX_LEN};
  for (size_t i = 0; i < sizeof(lengths) / sizeof(lengths[0]); i++) {
    unsigned char *line = line_of(lengths[i], 'a');
    struct script s = {line, lengths[i], 0, 0, 0};
    char what[80];
    snprintf(what, sizeof(what), "A line of %zu bytes comes back whole", lengths[i]);
    expect_line(what, &s, line, lengths[i]);
    free(line);
  }
}

static void a_line_over_the_limit_is_dropped_and_the_next_line_is_read(void) {
  const size_t lengths[] = {MAX_LEN + 1, MAX_LEN + 4096, 3 * MAX_LEN};
  for (size_t i = 0; i < sizeof(lengths) / sizeof(lengths[0]); i++) {
    const char *next = "data:next\n";
    unsigned char *bytes = line_of(lengths[i] + strlen(next), 'b');
    bytes[lengths[i] - 1] = '\n';
    memcpy(bytes + lengths[i], next, strlen(next));
    struct script s = {bytes, lengths[i] + strlen(next), 0, 7, 0};

    unsigned char untouched = 0;
    unsigned char *value = &untouched;
    size_t value_len = 12345;
    int ret = atclient_socket_read_line(script_read_byte, &s, '\n', MAX_LEN, &value, &value_len);
    check("A line over the limit fails the read as too long", ret == ATCLIENT_ERR_LINE_TOO_LONG);
    check("A dropped line is read to its end and no further", s.pos == lengths[i]);
    check("A dropped line leaves the caller's value alone", value == &untouched && value_len == 12345);
    expect_line("The line after a dropped line comes back whole", &s, (const unsigned char *)next, strlen(next));
    free(bytes);
  }
}

static void a_line_with_no_end_is_given_up_on(void) {
  const size_t give_up_len = (size_t)MAX_LEN * ATCLIENT_SOCKET_READ_GIVE_UP_FACTOR;
  const size_t n = give_up_len + 5000;
  unsigned char *bytes = malloc(n);
  if (bytes == NULL) {
    abort();
  }
  memset(bytes, 'c', n);
  struct script s = {bytes, n, 0, 0, 0};
  int ret = atclient_socket_read_line(script_read_byte, &s, '\n', MAX_LEN, NULL, NULL);
  check("A line with no end fails the read as unending", ret == ATCLIENT_ERR_LINE_UNENDING);
  check("A line with no end is read no further than the give up length", s.pos == give_up_len);
  free(bytes);
}

static void a_failed_read_fails_the_line_read(void) {
  // before the line starts, part-way through it, and while dropping
  const size_t lengths[] = {0, 1, 5000, MAX_LEN + 5000};
  for (size_t i = 0; i < sizeof(lengths) / sizeof(lengths[0]); i++) {
    unsigned char *bytes = malloc(lengths[i] + 1);
    if (bytes == NULL) {
      abort();
    }
    memset(bytes, 'd', lengths[i] + 1);
    struct script s = {bytes, lengths[i], 0, 0, 0};
    unsigned char *value = NULL;
    size_t value_len = 0;
    int ret = atclient_socket_read_line(script_read_byte, &s, '\n', MAX_LEN, &value, &value_len);
    if (lengths[i] == 0) {
      check("A read failing before the line starts fails with what the connection's read failed with",
            ret == TIMED_OUT);
    } else {
      check("A read failing part-way through a line fails as unending", ret == ATCLIENT_ERR_LINE_UNENDING);
    }
    check("A failed read returns no line", value == NULL && value_len == 0);
    free(bytes);
  }
}

// An atServer's prompt comes at the end of a reply, and the next line follows it whenever that line is sent
static void a_prompt_alone_is_not_part_of_a_line(void) {
  const char *after_prompt = "@alice@notification: later\n";
  struct script s = {(const unsigned char *)after_prompt, strlen("@alice@"), 0, 0, 0};
  unsigned char *value = NULL;
  size_t value_len = 0;
  int ret = atclient_socket_read_line(script_read_byte, &s, '\n', MAX_LEN, &value, &value_len);
  check("A read failing after only a prompt fails with what the connection's read failed with", ret == TIMED_OUT);
  check("and returns no line", value == NULL && value_len == 0);
  s.len = strlen(after_prompt);
  expect_line("and the next read returns the line after the prompt, whole", &s,
              (const unsigned char *)"notification: later\n", 20);

  // part of a prompt, an unauthenticated connection's prompt, and a prompt with the start of a line after it
  const char *cut[] = {"@", "@ali", "@@", "@alice@n", "@alice@bob@"};
  for (size_t i = 0; i < sizeof(cut) / sizeof(cut[0]); i++) {
    struct script c = {(const unsigned char *)cut[i], strlen(cut[i]), 0, 0, 0};
    ret = atclient_socket_read_line(script_read_byte, &c, '\n', MAX_LEN, NULL, NULL);
    check("A read failing after anything but a whole prompt and nothing more fails as unending",
          ret == ATCLIENT_ERR_LINE_UNENDING);
  }
}

static void a_line_can_be_read_and_thrown_away(void) {
  const char *text = "data:unwanted\ndata:wanted\n";
  struct script s = {(const unsigned char *)text, strlen(text), 0, 0, 0};
  int ret = atclient_socket_read_line(script_read_byte, &s, '\n', MAX_LEN, NULL, NULL);
  check("A line can be read with nowhere to put it", ret == 0);
  expect_line("The line after a discarded line comes back whole", &s, (const unsigned char *)"data:wanted\n", 12);
}

static void the_default_limit_is_the_atservers(void) {
  check("The default limit is what an atServer accepts", ATCLIENT_SOCKET_READ_MAX_LEN == 10240000);
}

// The socket here is initialised and never connected, so mbedtls fails every
// write of it at once, as it does on a connection that has been reset. The
// write must return that error. It used to try the same write again for ever
// (at_c 7d8e8a51), so an alarm ends this test if the write does not come back.
#define GIVE_UP_SECS 5

static void a_write_that_fails_for_good_returns_its_error(void) {
  struct atclient_tls_socket socket;
  atclient_tls_socket_init(&socket);

  // SIGALRM's default action ends the process, which fails the test
  alarm(GIVE_UP_SECS);
  const unsigned char command[] = "noop:0\r\n";
  const int ret = atclient_tls_socket_write(&socket, command, sizeof(command) - 1);
  alarm(0);

  atclient_tls_socket_free(&socket);
  check("A write to a socket that was never connected fails", ret != 0);
}

/* ── main ────────────────────────────────────────────────────────────────── */
int main() {
  // The reader logs each line it drops as an error, which these tests cause on purpose
  atlogger_set_logging_level(ATLOGGER_LOGGING_LEVEL_NONE);
  UNITY_BEGIN();
  RUN_TEST(lines_come_back_whole_and_in_order);
  RUN_TEST(lengths_around_the_block_size_and_the_limit);
  RUN_TEST(a_line_over_the_limit_is_dropped_and_the_next_line_is_read);
  RUN_TEST(a_line_with_no_end_is_given_up_on);
  RUN_TEST(a_failed_read_fails_the_line_read);
  RUN_TEST(a_prompt_alone_is_not_part_of_a_line);
  RUN_TEST(a_line_can_be_read_and_thrown_away);
  RUN_TEST(the_default_limit_is_the_atservers);
  RUN_TEST(a_write_that_fails_for_good_returns_its_error);
  return UNITY_END();
}
