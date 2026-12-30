// HTTP/1.1 responses over the net.c connection. Used by proto.c and github.c.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "proto.h"

#define SS_AGENT "SaveSync/1.0" // Cloudflare and GitHub reject requests without a User-Agent

typedef struct { int status; bool chunked, close; char sha[65], mac[65], date[32]; } Head;
SsResult httpHead(Head *h);
uint32_t httpDate(const char *s); // of the Date header, seconds since 1970 in UTC; 0: not understood
#define HTTP_TO_MAX 1800
extern char *g_httpTo;            // if set, httpHead leaves the Location header there
// Next piece of the body, whether it has a length or is chunked. *got = 0: end.
SsResult httpBody(const void **data, uint32_t *got);
