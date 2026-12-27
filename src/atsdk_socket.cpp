/**
 * @file atsdk_socket.cpp
 * @brief Arduino/ESP32 socket implementation for the atSDK
 *
 * Implements atclient_tls_socket_* functions using WiFiClientSecure.
 * This is the "external socket provider" that replaces the mbedTLS-based
 * socket implementation used on Linux/macOS.
 */

#include "atsdk_socket.h"
#include "atclient/socket.h"
#include "atclient/cacerts.h"
#include "atclient/constants.h"
#include "atlogger/atlogger.h"

// PEM fallback bundle — used when the ESP-IDF cert bundle is not available.
// ATSDK_TLS_MINIMAL_CERTS: 3-root subset covering atSign's known CAs (~5KB heap).
// Default (no flag): full 8-root bundle (~15KB heap).
#ifdef ATSDK_TLS_MINIMAL_CERTS
static const char atclient_cacerts_pem[] =
  LETS_ENCRYPT_ROOT
  GOOGLE_GTS_ROOT_R1
  GLOBALSIGN_ROOT_CA;
#else
static const char atclient_cacerts_pem[] =
  LETS_ENCRYPT_ROOT
  GOOGLE_GLOBAL_SIGN
  GLOBALSIGN_ROOT_CA
  GOOGLE_GTS_ROOT_R1
  GOOGLE_GTS_ROOT_R2
  GOOGLE_GTS_ROOT_R3
  GOOGLE_GTS_ROOT_R4
  ZEROSSL_INTERMEDIATE;
#endif

#include <WiFiClientSecure.h>
#include <esp_arduino_version.h>
#include <lwip/sockets.h>  // setsockopt, SO_KEEPALIVE, TCP_KEEP*
#include <cstring>
#include <cstdlib>

#define TAG "atsdk_socket"

// Default read timeout (5 seconds)
#define DEFAULT_READ_TIMEOUT_MS 5000

// How much of a line too long to hold is dropped, waiting for its
// terminator, before the connection is closed instead.
#define ATSDK_DROP_GIVE_UP_BYTES (4u * ATSDK_LINEBUF_MAX_SIZE)

// TCP keepalive on every TLS socket. A peer that vanishes without a FIN or
// RST (NAT table expiry, access point restart, atServer host failure) is
// otherwise never noticed: lwIP keeps the socket ESTABLISHED for ever and
// every read just times out. With probes the stack errors the socket within
// about a minute, mbedtls reports that, and the caller reconnects.
#define ATSDK_TCP_KEEPIDLE_S  30
#define ATSDK_TCP_KEEPINTVL_S 10
#define ATSDK_TCP_KEEPCNT     3

// A TLS handshake that stalls (half-open peer, overloaded server) blocks the
// calling task for the framework's default 120 s, past any task watchdog.
#define ATSDK_TLS_HANDSHAKE_TIMEOUT_S 20

static void set_tcp_keepalive(WiFiClientSecure *client) {
  int fd = client->fd();
  if (fd < 0) return;
  int yes = 1;
  int idle = ATSDK_TCP_KEEPIDLE_S, intvl = ATSDK_TCP_KEEPINTVL_S, cnt = ATSDK_TCP_KEEPCNT;
  setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &yes, sizeof(yes));
  setsockopt(fd, IPPROTO_TCP, TCP_KEEPIDLE, &idle, sizeof(idle));
  setsockopt(fd, IPPROTO_TCP, TCP_KEEPINTVL, &intvl, sizeof(intvl));
  setsockopt(fd, IPPROTO_TCP, TCP_KEEPCNT, &cnt, sizeof(cnt));
}

// ============================================================
// TLS Socket
// ============================================================

extern "C" {

void atclient_tls_socket_init(struct atclient_tls_socket *socket) {
  if (socket == NULL) return;
  socket->wifi_client = nullptr;
  socket->read_timeout_ms = DEFAULT_READ_TIMEOUT_MS;
  socket->configured = 0;
  socket->connected = 0;
  memset(&socket->read, 0, sizeof(socket->read));
}

int atclient_tls_socket_configure(struct atclient_tls_socket *socket,
                                  unsigned char *ca_pem, size_t ca_pem_len) {
  if (socket == NULL) return 1;

  WiFiClientSecure *client = new WiFiClientSecure();
  if (client == nullptr) {
    atlogger_log(TAG, ATLOGGER_LOGGING_LEVEL_ERROR, "Failed to allocate WiFiClientSecure\n");
    return 1;
  }

  // Certificate verification.
  // Prefer the ESP-IDF full Mozilla CA bundle when available: ~130 roots stored
  // in flash, zero heap cost, updates with the framework. Automatically used
  // when CONFIG_MBEDTLS_CERTIFICATE_BUNDLE=y is set in sdkconfig (no extra
  // build flag needed). Falls back to the embedded PEM bundle otherwise.
#ifdef CONFIG_MBEDTLS_CERTIFICATE_BUNDLE
  extern const uint8_t x509_crt_bundle_start[] asm("_binary_x509_crt_bundle_start");
#if ESP_ARDUINO_VERSION >= ESP_ARDUINO_VERSION_VAL(3, 0, 0)
  // Core 3.x requires the bundle size alongside the pointer.
  extern const uint8_t x509_crt_bundle_end[] asm("_binary_x509_crt_bundle_end");
  client->setCACertBundle(x509_crt_bundle_start, x509_crt_bundle_end - x509_crt_bundle_start);
#else
  client->setCACertBundle(x509_crt_bundle_start);
#endif
#else
  // Use provided CA or the built-in atclient PEM certs
  if (ca_pem != NULL && ca_pem_len > 0) {
    client->setCACert((const char *)ca_pem);
  } else {
    client->setCACert((const char *)atclient_cacerts_pem);
  }
#endif

  client->setTimeout(socket->read_timeout_ms / 1000);
  client->setHandshakeTimeout(ATSDK_TLS_HANDSHAKE_TIMEOUT_S);

  // Pre-allocate the read buffer once so atclient_tls_socket_read never
  // needs to malloc on every call.  Per-read malloc was the root cause of
  // spurious monitor/worker reconnects: when relay pbufs fragment the heap
  // the 4 KB malloc failed, the SDK returned a read error, and the daemon
  // tore down a perfectly healthy TLS connection to reconnect.
  // This block is never resized or moved. A line that does not fit it is
  // held in a second block, allocated for that line and freed after it
  // (see atsdk_linebuf.h); if that allocation fails only that line is lost.
  if (atsdk_linebuf_init(&socket->read) != 0) {
    atlogger_log(TAG, ATLOGGER_LOGGING_LEVEL_ERROR, "Failed to pre-allocate read buffer\n");
    delete client;
    return 1;
  }

  atsdk_linebuf_clear(&socket->read);
  socket->wifi_client = client;
  socket->configured = 1;
  return 0;
}

void atclient_tls_socket_free(struct atclient_tls_socket *socket) {
  if (socket == NULL) return;
  atsdk_linebuf_free(&socket->read);
  if (socket->wifi_client != nullptr) {
    WiFiClientSecure *client = (WiFiClientSecure *)socket->wifi_client;
    // stop() closes the socket if it is still open and frees the TLS
    // contexts whether or not it is; connected() would only add a probe.
    client->stop();
    delete client;
    socket->wifi_client = nullptr;
  }
  socket->configured = 0;
  socket->connected = 0;
}

int atclient_tls_socket_connect(struct atclient_tls_socket *socket,
                                const char *host, const uint16_t port) {
  if (socket == NULL || host == NULL) return 1;

  if (!socket->configured || socket->wifi_client == nullptr) {
    atlogger_log(TAG, ATLOGGER_LOGGING_LEVEL_ERROR,
                 "Socket not configured, call atclient_tls_socket_configure first\n");
    return 1;
  }

  WiFiClientSecure *client = (WiFiClientSecure *)socket->wifi_client;

  atlogger_log(TAG, ATLOGGER_LOGGING_LEVEL_DEBUG,
               "Connecting to %s:%u\n", host, port);

  if (!client->connect(host, port)) {
    atlogger_log(TAG, ATLOGGER_LOGGING_LEVEL_ERROR,
                 "TLS connect to %s:%u failed\n", host, port);
    return 1;
  }

  set_tcp_keepalive(client);
  atsdk_linebuf_clear(&socket->read);
  socket->connected = 1;
  atlogger_log(TAG, ATLOGGER_LOGGING_LEVEL_DEBUG,
               "Connected to %s:%u\n", host, port);
  return 0;
}

int atclient_tls_socket_disconnect(struct atclient_tls_socket *socket) {
  if (socket == NULL) return 1;
  if (socket->wifi_client != nullptr) {
    WiFiClientSecure *client = (WiFiClientSecure *)socket->wifi_client;
    client->stop();
  }
  atsdk_linebuf_clear(&socket->read);
  socket->connected = 0;
  return 0;
}

int atclient_tls_socket_write(struct atclient_tls_socket *socket,
                              const unsigned char *value, size_t value_len) {
  if (socket == NULL || value == NULL || value_len == 0) return 1;
  if (socket->wifi_client == nullptr || !socket->connected) return 1;

  WiFiClientSecure *client = (WiFiClientSecure *)socket->wifi_client;

  size_t written = 0;
  while (written < value_len) {
    size_t w = client->write(value + written, value_len - written);
    if (w == 0) {
      atlogger_log(TAG, ATLOGGER_LOGGING_LEVEL_ERROR,
                   "Write failed after %u/%u bytes\n", (unsigned)written, (unsigned)value_len);
      return 1;
    }
    written += w;
  }

  return 0;
}

int atclient_tls_socket_read(struct atclient_tls_socket *socket,
                             unsigned char **value, size_t *value_len,
                             const struct atclient_socket_read_options options) {
  if (value != NULL) *value = NULL;
  if (value_len != NULL) *value_len = 0;
  if (socket == NULL) return 1;
  if (socket->wifi_client == nullptr || !socket->connected) return 1;

  WiFiClientSecure *client = (WiFiClientSecure *)socket->wifi_client;

  // The persistent read buffer, allocated once at configure time, so a read
  // of an ordinary line never has to malloc while relay traffic has the heap
  // fragmented.
  struct atsdk_linebuf *lb = &socket->read;
  if (lb->buf == NULL) {
    atlogger_log(TAG, ATLOGGER_LOGGING_LEVEL_ERROR, "Read buffer not allocated\n");
    return 1;
  }

  // Both read modes stop at a terminator: the one asked for, or the '\n' that
  // ends the line carrying the prompt.
  const char until = (options.type == ATCLIENT_SOCKET_READ_UNTIL_CHAR) ? options.until_char : '\n';

  // A TLS session the stack has already ended (peer close, reset, keepalive
  // probes unanswered) can never deliver a line: say so now, rather than
  // letting the caller wait out a timeout on every read for ever.
  if (!client->connected()) {
    atlogger_log(TAG, ATLOGGER_LOGGING_LEVEL_DEBUG, "Connection is closed\n");
    atsdk_linebuf_clear(lb);
    return 1;
  }

  // Bytes an earlier read left behind stay in the buffer: the start of a
  // line it timed out inside of, or what followed the terminator it stopped
  // at. A message split across TCP segments is so returned whole, not as two
  // fragments that each fail to parse.
  size_t line_len = 0;
  bool have_data = lb->len > 0 || lb->dropping;
  unsigned long start = millis();
  const unsigned long timeout_ms = (unsigned long)socket->read_timeout_ms;

  for (;;) {
    int for_memory = 0;
    enum atsdk_linebuf_result found = atsdk_linebuf_next(lb, until, &line_len, &for_memory);
    if (found == ATSDK_LINEBUF_LINE) break;
    if (found == ATSDK_LINEBUF_DROPPED) {
      // The line could not be held, and is gone. The buffer dropped it up to
      // its terminator, so the stream is still in step with the peer and
      // the next read returns the next line; this read fails, because its
      // caller is owed a line that will never come.
      // NOTE if an earlier read timed out while this line was arriving, it
      // is that read's line, and this read's own is still to come. A caller
      // that pairs requests with responses has to reset the connection
      // after a timeout, as it always had to for a line it timed out inside.
      if (for_memory) {
        atlogger_log(TAG, ATLOGGER_LOGGING_LEVEL_ERROR,
                     "Dropped a line of %u bytes: no memory to hold it\n", (unsigned)line_len);
      } else {
        atlogger_log(TAG, ATLOGGER_LOGGING_LEVEL_ERROR,
                     "Dropped a line of %u bytes: the limit is %u (ATSDK_LINEBUF_MAX_SIZE)\n",
                     (unsigned)line_len, (unsigned)ATSDK_LINEBUF_MAX_SIZE);
      }
      return ATCLIENT_ERR_LINE_TOO_LONG;
    }

    if (lb->dropping && lb->dropped > ATSDK_DROP_GIVE_UP_BYTES) {
      // No terminator in all of this: not a long line, but a peer that is
      // not speaking the protocol. Close, so that the caller reconnects and
      // no later read takes the rest of it for a response.
      atlogger_log(TAG, ATLOGGER_LOGGING_LEVEL_ERROR,
                   "Closing the connection: %u bytes with no line terminator\n", (unsigned)lb->dropped);
      client->stop();
      socket->connected = 0;
      atsdk_linebuf_clear(lb);
      return ATCLIENT_ERR_LINE_UNENDING;
    }

    int avail = client->available();
    if (avail < 0) {
      // available() reports the TLS session ending, and has closed it
      atlogger_log(TAG, ATLOGGER_LOGGING_LEVEL_DEBUG, "Connection closed while reading\n");
      atsdk_linebuf_clear(lb);
      return 1;
    }
    if (avail > 0) {
      size_t room = 0;
      unsigned char *dst = atsdk_linebuf_room(lb, &room);
      size_t want = (size_t)avail < room ? (size_t)avail : room;
      int n = client->read(dst, want);
      if (n < 0) {
        atlogger_log(TAG, ATLOGGER_LOGGING_LEVEL_DEBUG, "Connection closed while reading\n");
        atsdk_linebuf_clear(lb);
        return 1;
      }
      if (n > 0) {
        atsdk_linebuf_added(lb, (size_t)n);
        have_data = true;
        start = millis(); // the timeout runs from the last byte received
      }
      continue;
    }

    // Nothing waiting. Allow three times the timeout once part of a line is
    // in, as a message split across segments on a lossy link arrives in
    // pieces; a clean timeout keeps what has arrived for the next read.
    unsigned long effective_timeout = have_data ? (timeout_ms * 3) : timeout_ms;
    if ((millis() - start) > effective_timeout) {
      return ATCLIENT_SSL_TIMEOUT_EXITCODE;
    }
    delay(1);
  }

  // Hand the line out, and keep whatever followed its terminator.
  if (value != NULL) {
    // Most at-protocol lines are small, so this malloc is tiny and succeeds
    // even under heap fragmentation. The caller frees it.
    *value = (unsigned char *)malloc(line_len + 1);
    if (*value == NULL) {
      // The line stays in the buffer for the next read: a monitor reads it
      // once there is memory again, and a caller that is owed a reply drops
      // it with a read that asks for no value.
      return ATCLIENT_ERR_LINE_NO_MEMORY;
    }
    memcpy(*value, lb->buf, line_len);
    (*value)[line_len] = '\0';
  }
  if (value_len != NULL) *value_len = line_len;

  atsdk_linebuf_consume(lb, line_len);
  return 0;
}

void atclient_tls_socket_set_read_timeout(struct atclient_tls_socket *socket,
                                          const int timeout_ms) {
  if (socket == NULL) return;
  socket->read_timeout_ms = timeout_ms;
  if (socket->wifi_client != nullptr) {
    WiFiClientSecure *client = (WiFiClientSecure *)socket->wifi_client;
    client->setTimeout(timeout_ms / 1000);
  }
}

// ============================================================
// Raw Socket (minimal, not commonly used on Arduino)
// ============================================================

void atclient_raw_socket_init(struct atclient_raw_socket *socket) {
  if (socket == NULL) return;
  socket->wifi_client = nullptr;
  socket->connected = 0;
}

void atclient_raw_socket_free(struct atclient_raw_socket *socket) {
  if (socket == NULL) return;
  if (socket->wifi_client != nullptr) {
    // Raw socket cleanup if needed
    socket->wifi_client = nullptr;
  }
  socket->connected = 0;
}

} // extern "C"
