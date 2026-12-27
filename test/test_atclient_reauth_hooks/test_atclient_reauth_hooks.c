/**
 * test_atclient_reauth_hooks.c
 *
 * What becomes of an atclient's connection and its hooks when it is
 * authenticated again, in particular when that authentication fails part-way.
 * Port of at_c's test_reauth_hooks.c (which covers at_c 8f84c207, 6507d49bb
 * and at_c#749, ported here by #33, #38 and #40).
 *
 * The atclient runs for real. Only the TLS socket is replaced, by the
 * scripted atServer below: this file defines every atclient_tls_socket_*
 * function the linked sources reference, so atclient_socket_mbedtls.c never
 * makes it into the binary.
 *
 * The scenarios build on one another in order, as a session does; they are
 * one story, not independent cases.
 */

#include <unity.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "atclient/atclient.h"
#include "atclient/atkeys.h"
#include "atclient/connection.h"
#include "atclient/connection_hooks.h"
#include "atclient/constants.h"
#include "atclient/request_options.h"
#include "atclient/socket.h"
#include "atlogger/atlogger.h"

void setUp() {}
void tearDown() {}

// Throwaway RSA-2048 key generated for tests only (same one at_c's test uses)
static const char *TEST_PRIVATE_KEY_B64 =
    "MIIEvQIBADANBgkqhkiG9w0BAQEFAASCBKcwggSjAgEAAoIBAQCWkE9G3HhNcsSi1z1R0N3z0ep1shnlQooP96l09sa5TnJk"
    "yBj21M5RCgMmqVVWWeYTI6fUh80d4ImCZrygaR52vSV9nfMPomBxsWRLImgbB6Hvudlf8TWkpMIfF4SBqC97aqG9eXsfrEiU"
    "jPCj6xPJG3D4cBjsZGbmnn67wiXe3EV+eHDXO6leQ+lEaWN6vFm4ddCJ6d1f6S9Wiyy3nCL95xxzkYSiSUYTTvv2Kn+qcFX9"
    "PA0P5MF68/zTKXw4WJy9xDlK75hBrkvddnYXwu3qKJzisUelsWUiDy8xzvksor23QxnU1NL0KcFpkuFN3bMY/zd8+gPfL65K"
    "nbGbbi4RAgMBAAECggEABiN8F/eFMCMtwTXlWiCZ7Aby+Dl6tM4xstT2I76r+4InR9Sgr++dOdCesETXJd4kc0NQ5GllA4LU"
    "GGz349JlW5H6pVR7RHfqVrhUzntoozF8eLmrEy5ScZQGFh5vWJny1aVTUtZRHsl3bBcS+JvtApYL1RU87uZpC54KrL0Nrjhc"
    "2ImQ4ZmsUMHcx+9hS/QXGkuyCRbKkkIKYIRKf5Lem7ECY/eSh3uXOMkKuoOcysDAhTqsxploaIS6l+j+JUI6NJRFVXuKwUnq"
    "kyYvT3/cka++QBTXgGlpTZzQyrMNuy42N7UXMJU6KMGwcDepkqqou8KzyliR/Bpw8/YTmPS8AQKBgQDKvTrbfe+cpMzkkR7m"
    "DVOU1tnD/GA+La2UnK6q+Vau51+PHvZ0WLt7LHnovvTbcHPa5dvhGRLwe3dBSy76k4QtfBGGb8HXmmGFd7uWtA0QF+DO0u9/"
    "Vr///hoMqgF3+A0gASwei55g7K62pM7VHxVNkgQWTuzwxTJzumN2Y3RoCQKBgQC+HiKfAnEKMTVWikUBtPDoSx0qwM/JQFqV"
    "4dhittva7rW5Tw1pSbvnm7F7HU8AW/I0ANeMarrq35HlPg3auLjko/OqQc0nqesQQmZTWQ8nQQFLx2mtvsJ57bf4a9dtckpe"
    "SzvgrrrIERN0W8ALMXF1xkTA40k16UcXdX59Oj5HyQKBgCmbkFq/i89wGwTFq7u2/HJNbb/FKdNY+IjJZyd7qIiYv4nV5uqV"
    "01RCGnrjxcjLWVuRVQDrbnGgRSdHUMroP3Y+QjJ++R9Qdbc4jW0uYofs/pwzuic+HIVjFuGGemquo7LvyqgyKzzlFi4xwKkI"
    "igyzbNdPN11qeyI5HHSNkLRRAoGAew9cj5pv+w3xHYwwsLMjgOkl/weBOB6MxBnFC9ibJPKA9GsEHlPY6kkwL6W//laFxz2I"
    "SF7JkMCYWk+5fgs1uuGZFmqzVeo5unOQcoDiOyFrqlZwxEMG9Q93lriPYEurca+3GW9gfaH3+shs3ZHqhDaLSGOWfuv51Wh7"
    "MKnjqGkCgYEAlJzJeoBIoyC4jZ1Vmm3kaJKQ/Q3L/KsnNnHH8ajEXHI6wdy5oD2CsF7VnodduHwVpNkVZMp15IXClr/KbYWL"
    "y+cpsyRBeiGoglreO2lxAuqP51FjQriaT5E/ox7nvy2jATAjX8i6BDLk69F0+6QL1cuHTHhz4Y6bkDCJrocSNfY=";

/* ── the scripted atServer ───────────────────────────────────────────────── */

#define PROMPT_ANON "@"
#define PROMPT_AUTHED "@alice@"

static struct {
  char rx[4096]; // sent by the atServer, not yet read by the client
  size_t rx_len;
  char late[256]; // a reply still on its way: lands once a read has timed out
  bool authenticated;
  bool slow_pkam; // the atServer takes longer than the read timeout to answer the next pkam:
  bool slow_scan; // likewise for the next scan
  bool open;
  bool unreachable; // the network, or the atServer, is down: nothing connects
  bool too_long;    // the next reply is longer than the client holds: it is read to its end and dropped
  int connects;
} srv;

static void srv_reply(const char *line, bool is_late) {
  char *dst = is_late ? srv.late : srv.rx + srv.rx_len;
  size_t room = is_late ? sizeof(srv.late) : sizeof(srv.rx) - srv.rx_len;
  int n = snprintf(dst, room, "%s\n%s", line, srv.authenticated ? PROMPT_AUTHED : PROMPT_ANON);
  if (!is_late) {
    srv.rx_len += (size_t)n;
  }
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

// A new connection: nothing the old one was owed arrives on it
int atclient_tls_socket_connect(struct atclient_tls_socket *socket, const char *host, const uint16_t port) {
  (void)socket;
  (void)host;
  (void)port;
  if (srv.unreachable) {
    return 1;
  }
  srv.connects++;
  srv.open = true;
  srv.authenticated = false;
  srv.late[0] = '\0';
  memcpy(srv.rx, PROMPT_ANON, strlen(PROMPT_ANON));
  srv.rx_len = strlen(PROMPT_ANON);
  return 0;
}

static bool is_verb(const unsigned char *value, size_t value_len, const char *verb) {
  return value_len >= strlen(verb) && strncmp((const char *)value, verb, strlen(verb)) == 0;
}

int atclient_tls_socket_write(struct atclient_tls_socket *socket, const unsigned char *value, size_t value_len) {
  (void)socket;
  if (!srv.open) {
    return 1;
  }
  if (is_verb(value, value_len, "from:")) {
    srv_reply("data:_3d9a0be1-fd4b-4b46-ae5d-39af4a5cd3d8@alice:f7c1b1c0-3c1b-4f0a-9d2e-2f4b9c2d7e11", false);
  } else if (is_verb(value, value_len, "pkam:")) {
    srv.authenticated = true;
    srv_reply("data:success", srv.slow_pkam);
    srv.slow_pkam = false;
  } else if (is_verb(value, value_len, "noop:")) {
    srv_reply("data:ok", false);
  } else if (is_verb(value, value_len, "scan")) {
    srv_reply("data:[\"public:signing_publickey@alice\"]", srv.slow_scan);
    srv.slow_scan = false;
  } else if (is_verb(value, value_len, "lookup:")) {
    srv_reply("data:a reply longer than the client holds", false);
    srv.too_long = true;
  } else if (is_verb(value, value_len, "llookup:")) {
    // longer than the 64 bytes the caller below has room for
    srv_reply("data:0123456789012345678901234567890123456789012345678901234567890123456789", false);
  } else {
    srv_reply("error:AT0003-Invalid syntax", false);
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
  if (end != NULL && srv.too_long) {
    srv.too_long = false;
    size_t dropped = (size_t)(end - srv.rx) + 1;
    memmove(srv.rx, srv.rx + dropped, srv.rx_len - dropped);
    srv.rx_len -= dropped;
    return ATCLIENT_ERR_LINE_TOO_LONG;
  }
  if (end == NULL) {
    // Nothing arrived within the read timeout. A reply that was on its way
    // lands after the client has given up on it.
    if (srv.late[0] != '\0') {
      size_t late_len = strlen(srv.late);
      memcpy(srv.rx + srv.rx_len, srv.late, late_len);
      srv.rx_len += late_len;
      srv.late[0] = '\0';
    }
    return ATCLIENT_SSL_TIMEOUT_EXITCODE;
  }
  size_t n = (size_t)(end - srv.rx) + 1;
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

/* ── the client ──────────────────────────────────────────────────────────── */

static atclient client;
static atclient_atkeys atkeys;
static atclient_authenticate_options auth_options;
static int hook_calls = 0;
static bool hook_reconnects = false;

static int authenticate(void) { return atclient_pkam_authenticate(&client, "@alice", &atkeys, &auth_options, NULL); }

// As an application that keeps its connection up does: check it before each
// write, and authenticate again if it has gone
static int pre_write_hook(atclient_connection_hook_params *params) {
  (void)params;
  hook_calls++;
  if (!hook_reconnects || atclient_is_connected(&client)) {
    return 0;
  }
  return authenticate();
}

static char reply[64];

static int send_command(const char *command) {
  size_t reply_len = 0;
  memset(reply, 0, sizeof(reply));
  return atclient_connection_send(&client.atserver_connection, (const unsigned char *)command, strlen(command),
                                  (unsigned char *)reply, sizeof(reply), &reply_len);
}

/* ── the story, in order ─────────────────────────────────────────────────── */

void test_authenticates_with_hooks_set_before(void) {
  atclient_atkeys_init(&atkeys);
  TEST_ASSERT_EQUAL_INT(0,
                        atclient_atkeys_populate_pkam_private_key(&atkeys, TEST_PRIVATE_KEY_B64,
                                                                  strlen(TEST_PRIVATE_KEY_B64)));
  // an atServer address, so that no atDirectory lookup is made
  auth_options.atserver_host = "alice.example";
  auth_options.atserver_port = 6464;
  auth_options.atdirectory_host = NULL;
  auth_options.atdirectory_port = 0;
  atclient_init(&client);

  TEST_ASSERT_EQUAL_INT(0, atclient_connection_hooks_enable(&client.atserver_connection));
  TEST_ASSERT_EQUAL_INT(0, atclient_connection_hooks_set(&client.atserver_connection,
                                                         ATCLIENT_CONNECTION_HOOK_TYPE_PRE_WRITE, pre_write_hook));
  TEST_ASSERT_EQUAL_INT(0, authenticate());
  hook_calls = 0;
  TEST_ASSERT_EQUAL_INT(0, send_command("scan\r\n"));
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, hook_calls, "her pre-write hook is called");
}

void test_reauthentication_keeps_the_hooks(void) {
  TEST_ASSERT_EQUAL_INT(0, authenticate());
  TEST_ASSERT_EQUAL_INT(2, srv.connects);
  hook_calls = 0;
  TEST_ASSERT_EQUAL_INT(0, send_command("scan\r\n"));
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, hook_calls, "her pre-write hook is still called after authenticating again");
}

void test_a_reply_too_long_for_the_caller_fails_the_send(void) {
  TEST_ASSERT_NOT_EQUAL(0, send_command("llookup:big@alice\r\n"));
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, send_command("noop:0\r\n"), "the next command still works");
  TEST_ASSERT_EQUAL_STRING_MESSAGE("data:ok", reply, "and reads its own reply");
}

void test_failed_authentication_closes_its_connection(void) {
  srv.slow_pkam = true;
  TEST_ASSERT_NOT_EQUAL_MESSAGE(0, authenticate(), "a pkam reply that misses the read timeout fails the auth");
  TEST_ASSERT_FALSE_MESSAGE(srv.open, "the connection it was made on is closed");
  TEST_ASSERT_FALSE_MESSAGE(atclient_is_connected(&client), "and @alice is not connected");
  TEST_ASSERT_TRUE_MESSAGE(atclient_connection_hooks_is_enabled(&client.atserver_connection),
                           "and her hooks are still set");
  hook_calls = 0;
  TEST_ASSERT_NOT_EQUAL_MESSAGE(0, send_command("noop:0\r\n"), "a command she sends fails");
  TEST_ASSERT_EQUAL_INT_MESSAGE(1, hook_calls, "her pre-write hook having been called");
  TEST_ASSERT_EQUAL_CHAR_MESSAGE('\0', reply[0], "without reading the late reply");
}

void test_a_reconnecting_hook_recovers_the_connection(void) {
  hook_reconnects = true;
  int connects_before = srv.connects;
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, send_command("noop:0\r\n"),
                                "a command sent after a failed authentication succeeds");
  TEST_ASSERT_EQUAL_STRING_MESSAGE("data:ok", reply, "and reads its own reply");
  TEST_ASSERT_EQUAL_INT_MESSAGE(connects_before + 1, srv.connects, "one new connection was made");
}

#define SCAN_REPLY "data:[\"public:signing_publickey@alice\"]"

// at_c#749: a connection whose read failed takes no further command, or the
// next command would read the reply this one gave up on
void test_a_slow_command_reply_closes_the_connection(void) {
  srv.slow_scan = true;
  int connects_before = srv.connects;
  TEST_ASSERT_NOT_EQUAL_MESSAGE(0, send_command("scan\r\n"), "a reply that misses the read timeout fails the send");
  TEST_ASSERT_FALSE_MESSAGE(srv.open, "and the connection it was sent on is closed");
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, send_command("scan\r\n"), "her next command is sent on a new connection");
  TEST_ASSERT_EQUAL_STRING_MESSAGE(SCAN_REPLY, reply, "and reads its own reply");
  TEST_ASSERT_EQUAL_INT_MESSAGE(connects_before + 1, srv.connects, "one new connection was made");
}

// The exception: a reply dropped as too long was read to its end, so the
// connection is at the start of the next line and stays up
void test_a_reply_longer_than_the_client_holds_keeps_the_connection(void) {
  int connects_before = srv.connects;
  TEST_ASSERT_EQUAL_INT_MESSAGE(ATCLIENT_ERR_LINE_TOO_LONG, send_command("lookup:huge@alice\r\n"),
                                "the send fails as too long");
  TEST_ASSERT_TRUE_MESSAGE(srv.open, "and the connection it was sent on stays open");
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, send_command("scan\r\n"), "her next command works");
  TEST_ASSERT_EQUAL_STRING_MESSAGE(SCAN_REPLY, reply, "and reads its own reply on that connection");
  TEST_ASSERT_EQUAL_INT_MESSAGE(connects_before, srv.connects, "no new connection was made");
}

void test_a_failed_reconnect_gets_another_go(void) {
  atclient_connection_disconnect(&client.atserver_connection);
  srv.slow_pkam = true;
  TEST_ASSERT_NOT_EQUAL_MESSAGE(0, send_command("noop:0\r\n"), "the command whose reconnect fails, fails");
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, send_command("noop:0\r\n"), "the next command reconnects");
  TEST_ASSERT_EQUAL_STRING_MESSAGE("data:ok", reply, "and reads its own reply");
}

// The scenario 6507d49bb (ported by #38) is about: reconnects made while the
// atServer is unreachable must not take the client's started flag with them,
// because put, get, notify and heartbeat refuse a client that isn't started
// before they get as far as the connection and its reconnect hook.
void test_an_unreachable_atserver_keeps_the_client_started(void) {
  atclient_connection_disconnect(&client.atserver_connection);
  srv.unreachable = true;
  TEST_ASSERT_NOT_EQUAL_MESSAGE(0, send_command("noop:0\r\n"), "each command fails while the atServer is down");
  TEST_ASSERT_NOT_EQUAL_MESSAGE(0, send_command("noop:0\r\n"), "each command fails while the atServer is down");
  TEST_ASSERT_TRUE_MESSAGE(atclient_connection_hooks_is_enabled(&client.atserver_connection),
                           "her hooks are still set");
  TEST_ASSERT_NOT_EQUAL_MESSAGE(0, atclient_send_heartbeat(&client), "a heartbeat fails too");
  srv.unreachable = false;
  // a heartbeat, as put, get and notify do, checks the client before it gets
  // as far as the connection and its hooks
  TEST_ASSERT_EQUAL_INT_MESSAGE(0, atclient_send_heartbeat(&client),
                                "once the atServer is back, her next heartbeat reconnects and is answered");
  TEST_ASSERT_EQUAL_INT(0, send_command("noop:0\r\n"));
  TEST_ASSERT_EQUAL_STRING_MESSAGE("data:ok", reply, "and her next command reads its own reply");
}

void test_free_releases_the_connection_and_the_hooks(void) {
  atclient_free(&client);
  TEST_ASSERT_FALSE(atclient_connection_hooks_is_enabled(&client.atserver_connection));
  TEST_ASSERT_FALSE(srv.open);
  atclient_atkeys_free(&atkeys);
}

/* ── main ────────────────────────────────────────────────────────────────── */
int main() {
  atlogger_set_logging_level(ATLOGGER_LOGGING_LEVEL_ERROR);
  UNITY_BEGIN();
  RUN_TEST(test_authenticates_with_hooks_set_before);
  RUN_TEST(test_reauthentication_keeps_the_hooks);
  RUN_TEST(test_a_reply_too_long_for_the_caller_fails_the_send);
  RUN_TEST(test_failed_authentication_closes_its_connection);
  RUN_TEST(test_a_reconnecting_hook_recovers_the_connection);
  RUN_TEST(test_a_slow_command_reply_closes_the_connection);
  RUN_TEST(test_a_reply_longer_than_the_client_holds_keeps_the_connection);
  RUN_TEST(test_a_failed_reconnect_gets_another_go);
  RUN_TEST(test_an_unreachable_atserver_keeps_the_client_started);
  RUN_TEST(test_free_releases_the_connection_and_the_hooks);
  return UNITY_END();
}
