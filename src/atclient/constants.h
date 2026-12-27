#ifndef ATCLIENT_CONSTANTS_H
#define ATCLIENT_CONSTANTS_H
#include "../atchops/platform.h" // IWYU pragma: keep
#ifdef __cplusplus
extern "C" {
#endif

#define ATCLIENT_ATDIRECTORY_PRODUCTION_HOST "root.atsign.org"
#define ATCLIENT_ATDIRECTORY_PRODUCTION_PORT 64

#define ATCLIENT_ATSIGN_INNER_LEN 55                             // 55 utf7 chars
#define ATCLIENT_ATSIGN_FULL_LEN (1 + ATCLIENT_ATSIGN_INNER_LEN) // '@' + 55 utf7 chars

#define ATCLIENT_CLIENT_READ_TIMEOUT_MS (3 * 1000)  // 3 seconds to time out if no data is available
#define ATCLIENT_MONITOR_READ_TIMEOUT_MS (3 * 1000) // 3 seconds to time out if no data is available

#define ATCLIENT_CONNECTION_MAX_READ_TRIES                                                                             \
  50 // if 0 bytes are read after 10 consecutive retries, the read is unsuccessful. See connection.c

#define ATCLIENT_MONITOR_BUFFER_LEN 4096 // max chunk size monitor can read at once

// The mbedTLS socket's limits, which a host build uses. A device has neither: its socket's limit is
// ATSDK_LINEBUF_MAX_SIZE (atsdk_linebuf.h), far smaller.
#if !defined(ATCLIENT_SOCKET_PROVIDER_EXTERNAL)
// The longest line the mbedTLS socket will hold from an atServer, counting its line ending. An atServer accepts
// nothing longer than this (10240000 bytes), so a longer line is not one an atServer should send. A longer line is
// dropped, not returned.
#ifndef ATCLIENT_SOCKET_READ_MAX_LEN
#define ATCLIENT_SOCKET_READ_MAX_LEN 10240000
#endif

// A line with no end is read, and dropped, up to this many times ATCLIENT_SOCKET_READ_MAX_LEN before the client gives
// up on it.
#ifndef ATCLIENT_SOCKET_READ_GIVE_UP_FACTOR
#define ATCLIENT_SOCKET_READ_GIVE_UP_FACTOR 4
#endif
#endif // !ATCLIENT_SOCKET_PROVIDER_EXTERNAL

#define ATCLIENT_ERR_AT0015_KEY_NOT_FOUND (-0x1980)
// A line too long to hold, or one there was no memory to hold, was dropped. The connection is at the start of the
// next line and can still be used.
#define ATCLIENT_ERR_LINE_TOO_LONG (-0x1981)
// A line was abandoned before its end. The connection is part-way through that line and must be closed.
#define ATCLIENT_ERR_LINE_UNENDING (-0x1982)
// Not in at_c, and returned only by the Arduino socket: a whole line has arrived, and there was no memory to hand it
// out. The line is kept, and the next read returns it, so the connection can still be used by a reader that wants
// that line.
#define ATCLIENT_ERR_LINE_NO_MEMORY (-0x1990)

#define ATCLIENT_DATA_TOKEN "data:"

#define ATCLIENT_CRAM_PREFIX "cram"
#define ATCLIENT_CRAM_COMMAND_LEN 135

#define BLK "\e[0;30m"
#define RED "\e[0;31m"
#define GRN "\e[0;32m"
#define YEL "\e[0;33m"
#define BLU "\e[0;34m"
#define MAG "\e[0;35m"
#define CYN "\e[0;36m"
#define WHT "\e[0;37m"

// Regular bold text
#define BBLK "\e[1;30m"
#define BRED "\e[1;31m"
#define BGRN "\e[1;32m"
#define BYEL "\e[1;33m"
#define BBLU "\e[1;34m"
#define BMAG "\e[1;35m"
#define BCYN "\e[1;36m"
#define BWHT "\e[1;37m"

// Regular underline text
#define UBLK "\e[4;30m"
#define URED "\e[4;31m"
#define UGRN "\e[4;32m"
#define UYEL "\e[4;33m"
#define UBLU "\e[4;34m"
#define UMAG "\e[4;35m"
#define UCYN "\e[4;36m"
#define UWHT "\e[4;37m"

// Regular background
#define BLKB "\e[40m"
#define REDB "\e[41m"
#define GRNB "\e[42m"
#define YELB "\e[43m"
#define BLUB "\e[44m"
#define MAGB "\e[45m"
#define CYNB "\e[46m"
#define WHTB "\e[47m"

// High intensty background
#define BLKHB "\e[0;100m"
#define REDHB "\e[0;101m"
#define GRNHB "\e[0;102m"
#define YELHB "\e[0;103m"
#define BLUHB "\e[0;104m"
#define MAGHB "\e[0;105m"
#define CYNHB "\e[0;106m"
#define WHTHB "\e[0;107m"

// High intensty text
#define HBLK "\e[0;90m"
#define HRED "\e[0;91m"
#define HGRN "\e[0;92m"
#define HYEL "\e[0;93m"
#define HBLU "\e[0;94m"
#define HMAG "\e[0;95m"
#define HCYN "\e[0;96m"
#define HWHT "\e[0;97m"

// Bold high intensity text
#define BHBLK "\e[1;90m"
#define BHRED "\e[1;91m"
#define BHGRN "\e[1;92m"
#define BHYEL "\e[1;93m"
#define BHBLU "\e[1;94m"
#define BHMAG "\e[1;95m"
#define BHCYN "\e[1;96m"
#define BHWHT "\e[1;97m"

// Reset
#define ATCLIENT_RESET "\e[0m"
#define CRESET "\e[0m"
#define COLOR_RESET "\e[0m"

#ifdef __cplusplus
}
#endif
#endif
