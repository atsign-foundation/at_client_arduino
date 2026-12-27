/**
 * test_atclient_connection_hooks.c
 *
 * What happens when a hook enables or disables hooks in the middle of the
 * operation that is running it. try_hooks used to be computed once, before
 * the first hook of an operation, so a pre_write hook that disabled hooks
 * left the later hook sites reading through the freed, NULL ctx->hooks
 * (upstream at_c#757, ported here as #35). Hooks availability is now
 * re-evaluated at every hook site.
 *
 * Also covers atclient_connection_read (#36), which parsed the caller's
 * uninitialized output buffer instead of the line it had just read, and
 * null-terminated through the wrong pointer; and what it does with its
 * connection when the read fails (upstream at_c#749, ported here for #40).
 *
 * The connection runs for real against the scripted socket below: the stubs
 * define every atclient_tls_socket_* function the linked sources reference,
 * so atclient_socket_mbedtls.c is never pulled in (see test_sources.c).
 */

#include <unity.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "atclient/atkeys.h"
#include "atclient/connection.h"
#include "atclient/connection_hooks.h"
#include "atclient/constants.h"
#include "atclient/socket.h"

void setUp() {}
void tearDown() {}

/* atclient_atclient_utils.c (linked in for find_index_past_at_prompt) also
 * defines populate_atkeys_from_homedir, which no test here calls. Stubbing
 * the one atkeys function it references keeps the atkeys sources out of the
 * binary. */
int atclient_atkeys_populate_from_path(atclient_atkeys *atkeys, const char *path) {
  (void)atkeys;
  (void)path;
  return 1;
}

/* ── the scripted socket ─────────────────────────────────────────────────── */

static struct {
  char rx[128];
  size_t rx_len;
  bool open;
  bool no_memory; // the next read that asks for a line has no memory to hand it out: the line is kept
  bool too_long; // the next reply is longer than the client holds: it is read to its end and dropped
} srv;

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
  srv.rx[0] = '@';
  srv.rx_len = 1;
  return 0;
}
int atclient_tls_socket_write(struct atclient_tls_socket *socket, const unsigned char *value, size_t value_len) {
  (void)socket;
  (void)value;
  (void)value_len;
  if (!srv.open) {
    return 1;
  }
  const char *reply = "data:ok\n@";
  if (srv.rx_len + strlen(reply) <= sizeof(srv.rx)) {
    memcpy(srv.rx + srv.rx_len, reply, strlen(reply));
    srv.rx_len += strlen(reply);
  }
  return 0;
}
int atclient_tls_socket_read(struct atclient_tls_socket *socket, unsigned char **value, size_t *value_len,
                             const struct atclient_socket_read_options options) {
  (void)socket;
  if (!srv.open) {
    return 1;
  }
  char *end = memchr(srv.rx, options.until_char, srv.rx_len);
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
    memmove(srv.rx, srv.rx + n, srv.rx_len - n);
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
  memmove(srv.rx, srv.rx + n, srv.rx_len - n);
  srv.rx_len -= n;
  return 0;
}

/* ── the hooks ───────────────────────────────────────────────────────────── */

static atclient_connection conn;
static int post_write_calls = 0;

static int post_write_hook(atclient_connection_hook_params *params) {
  (void)params;
  post_write_calls++;
  return 0;
}

/* A hook done with its work: switches hooks off and lets the write continue */
static int disabling_pre_write_hook(atclient_connection_hook_params *params) {
  (void)params;
  atclient_connection_hooks_disable(&conn);
  return 0;
}

/* A hook that hands over: replaces the hooks mid-call with a post_write one */
static int replacing_pre_write_hook(atclient_connection_hook_params *params) {
  (void)params;
  atclient_connection_hooks_disable(&conn);
  if (atclient_connection_hooks_enable(&conn) != 0) {
    return 1;
  }
  return atclient_connection_hooks_set(&conn, ATCLIENT_CONNECTION_HOOK_TYPE_POST_WRITE, post_write_hook);
}

/* ── helpers ─────────────────────────────────────────────────────────────── */

static void fresh_connection(void) {
  memset(&srv, 0, sizeof(srv));
  atclient_connection_init(&conn, ATCLIENT_CONNECTION_TYPE_ATSERVER);
  TEST_ASSERT_EQUAL_INT(0, atclient_connection_connect(&conn, "alice.example", 6464));
}

static void close_connection(void) {
  atclient_connection_disconnect(&conn);
  atclient_connection_free(&conn);
}

static int write_line(void) {
  const char *line = "noop:0\r\n";
  return atclient_connection_write(&conn, (const unsigned char *)line, strlen(line));
}

static void enable_with_pre_write(int (*hook)(atclient_connection_hook_params *)) {
  TEST_ASSERT_EQUAL_INT(0, atclient_connection_hooks_enable(&conn));
  TEST_ASSERT_EQUAL_INT(0, atclient_connection_hooks_set(&conn, ATCLIENT_CONNECTION_HOOK_TYPE_PRE_WRITE, hook));
}

/* ── cases ───────────────────────────────────────────────────────────────── */

/* A pre_write hook that disables hooks and returns 0: the write finishes,
 * and the post_write check does not read through the freed hooks */
void test_write_survives_hook_that_disables_hooks(void) {
  fresh_connection();
  enable_with_pre_write(disabling_pre_write_hook);
  TEST_ASSERT_EQUAL_INT(0, write_line());
  TEST_ASSERT_NULL(conn.hooks);
  TEST_ASSERT_FALSE(atclient_connection_hooks_is_enabled(&conn));
  TEST_ASSERT_EQUAL_INT(0, write_line()); /* and a write with hooks off still works */
  close_connection();
}

/* A pre_write hook that replaces the hooks mid-call: the post_write hook it
 * installed is picked up by the same write */
void test_write_picks_up_hooks_replaced_mid_call(void) {
  fresh_connection();
  enable_with_pre_write(replacing_pre_write_hook);
  post_write_calls = 0;
  TEST_ASSERT_EQUAL_INT(0, write_line());
  TEST_ASSERT_EQUAL_INT(1, post_write_calls);
  close_connection();
}

/* send, where the reconnect hooks live, has three more hook sites after its
 * pre_write hook: post_write, pre_read and post_read all survive a hook that
 * disables hooks */
void test_send_survives_hook_that_disables_hooks(void) {
  fresh_connection();
  enable_with_pre_write(disabling_pre_write_hook);
  unsigned char recv[64];
  size_t recv_len = 0;
  memset(recv, 0, sizeof(recv));
  TEST_ASSERT_EQUAL_INT(0, atclient_connection_send(&conn, (const unsigned char *)"noop:0\r\n", 8, recv, sizeof(recv),
                                                    &recv_len));
  TEST_ASSERT_NULL(conn.hooks);
  close_connection();
}

/* atclient_connection_read parses the line it read, not the caller's
 * uninitialized output buffer, and null-terminates inside that line (#36) */
void test_connection_read_returns_the_line(void) {
  fresh_connection();
  TEST_ASSERT_EQUAL_INT(0, write_line()); /* queues "data:ok\n@" on the scripted socket */
  unsigned char *value = NULL;
  size_t value_len = 0;
  TEST_ASSERT_EQUAL_INT(0, atclient_connection_read(&conn, &value, &value_len));
  TEST_ASSERT_NOT_NULL(value);
  TEST_ASSERT_EQUAL_STRING("data:ok", (const char *)value);
  free(value);
  close_connection();
}

/* connection_read's documentation says a NULL value_len skips setting the
 * length; the length, the debug log and the post_read hook must not read
 * through it */
void test_connection_read_takes_a_null_value_len(void) {
  fresh_connection();
  TEST_ASSERT_EQUAL_INT(0, write_line());
  TEST_ASSERT_EQUAL_INT(0, atclient_connection_hooks_enable(&conn));
  post_write_calls = 0; /* reused as a post_read counter here */
  TEST_ASSERT_EQUAL_INT(0, atclient_connection_hooks_set(&conn, ATCLIENT_CONNECTION_HOOK_TYPE_POST_READ, post_write_hook));
  unsigned char *value = NULL;
  TEST_ASSERT_EQUAL_INT(0, atclient_connection_read(&conn, &value, NULL));
  TEST_ASSERT_NOT_NULL(value);
  TEST_ASSERT_EQUAL_STRING("data:ok", (const char *)value);
  TEST_ASSERT_EQUAL_INT(1, post_write_calls);
  free(value);
  close_connection();
}

/* A reply dropped as too long was read to its end: the read fails, the
 * connection stays open, and the next reply is read whole (at_c#749) */
void test_connection_read_keeps_the_connection_after_a_reply_dropped_as_too_long(void) {
  fresh_connection();
  TEST_ASSERT_EQUAL_INT(0, write_line()); /* the reply that will be dropped */
  TEST_ASSERT_EQUAL_INT(0, write_line()); /* and the one after it */
  srv.too_long = true;
  unsigned char *value = NULL;
  TEST_ASSERT_EQUAL_INT(ATCLIENT_ERR_LINE_TOO_LONG, atclient_connection_read(&conn, &value, NULL));
  TEST_ASSERT_TRUE(srv.open);
  TEST_ASSERT_EQUAL_INT(0, atclient_connection_read(&conn, &value, NULL));
  TEST_ASSERT_EQUAL_STRING("data:ok", (const char *)value);
  free(value);
  close_connection();
}

/* A reply the socket had no memory to hand out is whole in the socket: the
 * read fails and drops it, so the next read does not take it for its own */
void test_connection_read_drops_a_reply_there_was_no_memory_for(void) {
  fresh_connection();
  TEST_ASSERT_EQUAL_INT(0, write_line()); /* the reply there is no memory for */
  srv.no_memory = true;
  unsigned char *value = NULL;
  TEST_ASSERT_EQUAL_INT(ATCLIENT_ERR_LINE_NO_MEMORY, atclient_connection_read(&conn, &value, NULL));
  TEST_ASSERT_TRUE(srv.open);
  TEST_ASSERT_EQUAL_size_t_MESSAGE(1, srv.rx_len, "that reply is gone: only the prompt after it is left");
  close_connection();
}

/* Any other failed read, a timeout included, closes the connection: it is
 * part-way through a reply, which the next read would take for its own */
void test_connection_read_closes_the_connection_after_a_failed_read(void) {
  fresh_connection(); /* nothing but the prompt has arrived */
  unsigned char *value = NULL;
  TEST_ASSERT_NOT_EQUAL(0, atclient_connection_read(&conn, &value, NULL));
  TEST_ASSERT_FALSE(srv.open);
  close_connection();
}

/* ── main ────────────────────────────────────────────────────────────────── */
int main() {
  UNITY_BEGIN();
  RUN_TEST(test_write_survives_hook_that_disables_hooks);
  RUN_TEST(test_write_picks_up_hooks_replaced_mid_call);
  RUN_TEST(test_send_survives_hook_that_disables_hooks);
  RUN_TEST(test_connection_read_returns_the_line);
  RUN_TEST(test_connection_read_takes_a_null_value_len);
  RUN_TEST(test_connection_read_keeps_the_connection_after_a_reply_dropped_as_too_long);
  RUN_TEST(test_connection_read_drops_a_reply_there_was_no_memory_for);
  RUN_TEST(test_connection_read_closes_the_connection_after_a_failed_read);
  return UNITY_END();
}
