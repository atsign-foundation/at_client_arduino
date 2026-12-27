/*
 * test_sources.c — compiled as C (not C++) so that C-only constructs work.
 * PlatformIO compiles all files in a test directory into one binary.
 *
 * atclient_socket_mbedtls.c is deliberately not included: the test file
 * defines every atclient_tls_socket_* function these sources reference, so
 * the monitor reads from the scripted atServer there instead of a real one.
 */
#include "../../src/atlogger_atlogger.c"
#include "../../src/atcommons_memory_util.c"
#include "../../src/atclient_socket.c"
#include "../../src/atclient_connection_hooks.c"
#include "../../src/atclient_connection.c"
#include "../../src/atclient_atclient_utils.c"
#include "../../src/atclient_atdirectory.c"
#include "../../src/atclient_atclient.c"
#include "../../src/atclient_atserver_message.c"
#include "../../src/atclient_metadata.c"
#include "../../src/atclient_atkey.c"
#include "../../src/atclient_atnotification.c"
#include "../../src/atclient_encryption_key_helpers.c"
#include "../../src/atclient_monitor.c"
