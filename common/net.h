// One TCP connection, with or without TLS, with a deadline and cancellation. Only one at a time.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "proto.h"

const char *netFailed(void); // at which step the last connection failed, for the log
// NET_TLS encrypts but doesn't check who answers: for our server, which already signs what it says.
// NET_TLS_CHECK also checks the certificate (roots.h) and that it belongs to `host`.
typedef enum { NET_PLAIN, NET_TLS, NET_TLS_CHECK } NetKind;
SsResult netOpen(const char *host, uint16_t port, NetKind kind);
extern bool g_netHold;    // what is being asked can't be asked again: don't cut it off halfway
bool netClockWrong(void); // the certificate is not valid because of the date: the console's clock is wrong
void netClose(void);
bool netIsOpen(void);
SsResult netSend(const void *data, uint32_t len);
SsResult netFlush(void);                                 // before waiting for a response
SsResult netRecv(void *buf, uint32_t cap, uint32_t *got); // got = 0: the other side closed
