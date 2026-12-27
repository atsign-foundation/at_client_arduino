/**
 * test_atclient_monitor_read.c
 *
 * What atclient_monitor_read does with its connection when its read fails
 * (upstream at_c#749, ported here for #40): a read that fails closes the
 * connection, except a line dropped as too long, which was read to its end
 * and leaves the connection at the start of the next line, and a line the
 * socket had no memory to hand out, which it keeps for the next read. A read
 * that times out is not a failure but an empty message.
 *
 * Port of at_c's test_monitor_read.c. Upstream's cases for a read that fails
 * part-way through a line are not here: this port's socket keeps the start
 * of such a line for the next read (see atsdk_linebuf.h), so the monitor
 * never sees that failure.
 *
 * The monitor runs for real. Only the TLS socket is replaced, by the
 * scripted atServer below: this file defines every atclient_tls_socket_*
 * function the linked sources reference, so atclient_socket_mbedtls.c never
 * makes it into the binary.
 */

#include <unity.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "atclient/atclient.h"
#include "atclient/connection.h"
#include "atclient/constants.h"
#include "atclient/monitor.h"
#include "atclient/socket.h"
#include "atlogger/atlogger.h"

void setUp() {}
void tearDown() {}

/* ── the scripted atServer ───────────────────────────────────────────────── */

static struct {
  const char *rx; // sent by the atServer, not yet read by the client
  size_t rx_len;
  bool open;
  bool no_memory; // the next read that asks for a line has no memory to hand it out: the line is kept
  bool too_long; // the next line is longer than the client holds: it is read to its end and dropped
  int fails;     // what the next read fails with, if not 0
} srv;

static void srv_send(const char *text) {
  srv.rx = text;
  srv.rx_len = strlen(text);
}

void atclient_tls_socket_init(struct atclient_tls_socket *socket) { (void)socket; }
void atclient_tls_socket_free(struct atclient_tls_socket *socket) {
  (void)socket;
  srv.open = false;
}
void atclient_tls_socket_set_read_timeout(struct atclient_tls_socket *socket, const int timeout_ms) {
  (void)socket;
  (void)timeout_ms;
}
int atclient_tls_socket_configure(struct atclient_tls_socket *socket, unsigned char *ca_pem, size_t ca_pem_len) {
  (void)socket;
  (void)ca_pem;
  (void)ca_pem_len;
  return 0;
}
int atclient_tls_socket_disconnect(struct atclient_tls_socket *socket) {
  (void)socket;
  srv.open = false;
  return 0;
}
int atclient_tls_socket_connect(struct atclient_tls_socket *socket, const char *host, const uint16_t port) {
  (void)socket;
  (void)host;
  (void)port;
  srv.open = true;
  srv_send("@");
  return 0;
}
int atclient_tls_socket_write(struct atclient_tls_socket *socket, const unsigned char *value, size_t value_len) {
  (void)socket;
  (void)value;
  (void)value_len;
  return srv.open ? 0 : 1;
}
int atclient_tls_socket_read(struct atclient_tls_socket *socket, unsigned char **value, size_t *value_len,
                             const struct atclient_socket_read_options options) {
  (void)socket;
  if (!srv.open) {
    return 1;
  }
  if (srv.fails != 0) {
    int ret = srv.fails;
    srv.fails = 0;
    return ret;
  }
  const char *end = memchr(srv.rx, options.until_char, srv.rx_len);
  if (end == NULL) {
    return ATCLIENT_SSL_TIMEOUT_EXITCODE;
  }
  size_t n = (size_t)(end - srv.rx) + 1;
  if (srv.no_memory && value != NULL) {
    srv.no_memory = false;
    return ATCLIENT_ERR_LINE_NO_MEMORY;
  }
  if (srv.too_long) {
    srv.too_long = false;
    srv.rx += n;
    srv.rx_len -= n;
    return ATCLIENT_ERR_LINE_TOO_LONG;
  }
  if (value != NULL) {
    *value = malloc(n);
    if (*value == NULL) {
      return 1;
    }
    memcpy(*value, srv.rx, n);
  }
  if (value_len != NULL) {
    *value_len = n;
  }
  srv.rx += n;
  srv.rx_len -= n;
  return 0;
}

/* ── the monitor ─────────────────────────────────────────────────────────── */

static atclient monitor;
static atclient worker;
static atclient_monitor_message message;

static int monitor_read(void) {
  atclient_monitor_message_init(&message);
  return atclient_monitor_read(&monitor, &worker, &message, NULL);
}

static bool is_data(const char *data) {
  return message.type == ATCLIENT_MONITOR_MESSAGE_TYPE_DATA_RESPONSE && message.data_response != NULL &&
         strncmp(message.data_response, data, strlen(data)) == 0;
}

static void connect_monitor(void) {
  TEST_ASSERT_EQUAL_INT(0, atclient_connection_connect(&monitor.atserver_connection, "alice.example", 6464));
}

/* ── cases ───────────────────────────────────────────────────────────────── */

void test_a_read_that_times_out_is_an_empty_message(void) {
  connect_monitor();
  srv_send(""); /* nothing has arrived */
  TEST_ASSERT_EQUAL_INT(0, monitor_read());
  TEST_ASSERT_EQUAL_INT(ATCLIENT_MONITOR_MESSAGE_TYPE_EMPTY, message.type);
  TEST_ASSERT_TRUE_MESSAGE(srv.open, "and leaves the connection open");
  atclient_monitor_message_free(&message);

  srv_send("data:ok\n");
  TEST_ASSERT_EQUAL_INT(0, monitor_read());
  TEST_ASSERT_TRUE_MESSAGE(is_data("ok"), "and the next line is read whole");
  atclient_monitor_message_free(&message);
}

void test_a_line_dropped_as_too_long_keeps_the_connection(void) {
  connect_monitor();
  srv_send("data:dropped\ndata:ok\n");
  srv.too_long = true;
  TEST_ASSERT_NOT_EQUAL(0, monitor_read());
  TEST_ASSERT_EQUAL_INT(ATCLIENT_MONITOR_ERROR_READ, message.type);
  TEST_ASSERT_EQUAL_INT(ATCLIENT_ERR_LINE_TOO_LONG, message.error_read.error_code);
  TEST_ASSERT_TRUE_MESSAGE(srv.open, "and leaves the connection open");
  atclient_monitor_message_free(&message);

  TEST_ASSERT_EQUAL_INT(0, monitor_read());
  TEST_ASSERT_TRUE_MESSAGE(is_data("ok"), "and the next line is read whole");
  atclient_monitor_message_free(&message);
}

/* Arduino socket only. A monitor is owed no particular line, so the one
 * there was no memory to hand out is still wanted: it is kept, the
 * connection stays up, and the next read returns it */
void test_a_line_there_was_no_memory_for_is_read_next_time(void) {
  connect_monitor();
  srv_send("data:kept\n");
  srv.no_memory = true;
  TEST_ASSERT_NOT_EQUAL(0, monitor_read());
  TEST_ASSERT_EQUAL_INT(ATCLIENT_MONITOR_ERROR_READ, message.type);
  TEST_ASSERT_EQUAL_INT(ATCLIENT_ERR_LINE_NO_MEMORY, message.error_read.error_code);
  TEST_ASSERT_TRUE_MESSAGE(srv.open, "and leaves the connection open");
  atclient_monitor_message_free(&message);

  TEST_ASSERT_EQUAL_INT(0, monitor_read());
  TEST_ASSERT_TRUE_MESSAGE(is_data("kept"), "and the next read returns that line");
  atclient_monitor_message_free(&message);
}

/* Once for each kind of failure a socket reports: a line abandoned before
 * its end, and anything else (here a closed session) */
static void a_failed_read_closes_the_connection(int fails_with) {
  connect_monitor();
  srv_send("data:tail\n");
  srv.fails = fails_with;
  TEST_ASSERT_NOT_EQUAL(0, monitor_read());
  TEST_ASSERT_EQUAL_INT(ATCLIENT_MONITOR_ERROR_READ, message.type);
  TEST_ASSERT_EQUAL_INT(fails_with, message.error_read.error_code);
  TEST_ASSERT_FALSE_MESSAGE(srv.open, "and closes the connection");
  atclient_monitor_message_free(&message);

  TEST_ASSERT_NOT_EQUAL(0, monitor_read());
  TEST_ASSERT_EQUAL_INT(ATCLIENT_MONITOR_ERROR_READ, message.type);
  TEST_ASSERT_FALSE_MESSAGE(is_data("tail"), "and the next read does not return what followed");
  atclient_monitor_message_free(&message);
}

void test_a_failed_read_closes_the_connection(void) {
  a_failed_read_closes_the_connection(ATCLIENT_ERR_LINE_UNENDING);
  a_failed_read_closes_the_connection(1);
}

/* at_c fb51b5ac, already in this port and until now untested here */
void test_a_line_that_cannot_be_parsed_leaves_no_message_to_free(void) {
  connect_monitor();
  srv_send("a line with no colon\n");
  TEST_ASSERT_NOT_EQUAL(0, monitor_read());
  TEST_ASSERT_NULL(message.atserver_message);
  atclient_monitor_message_free(&message);
}

/* ── main ────────────────────────────────────────────────────────────────── */
int main() {
  atlogger_set_logging_level(ATLOGGER_LOGGING_LEVEL_NONE);
  atclient_init(&monitor);
  atclient_init(&worker);
  UNITY_BEGIN();
  RUN_TEST(test_a_read_that_times_out_is_an_empty_message);
  RUN_TEST(test_a_line_dropped_as_too_long_keeps_the_connection);
  RUN_TEST(test_a_line_there_was_no_memory_for_is_read_next_time);
  RUN_TEST(test_a_failed_read_closes_the_connection);
  RUN_TEST(test_a_line_that_cannot_be_parsed_leaves_no_message_to_free);
  int failed = UNITY_END();
  atclient_free(&monitor);
  atclient_free(&worker);
  return failed;
}
