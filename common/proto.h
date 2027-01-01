// Server client: HTTP with signed requests and responses (see server/).
#pragma once
#include <stdint.h>
extern volatile uint32_t g_ssMoved; // how far the save being sent or received has got, in bytes
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum {
    SS_OK,
    SS_NOT_PAIRED,
    SS_OFFLINE,
    SS_ERR_NET,       // the server doesn't respond
    SS_ERR_AUTH,      // the server doesn't recognise this console
    SS_ERR_PROTO,     // response with a bad signature or that makes no sense
    SS_ERR_IO,        // SD card
    SS_ERR_SERVER,    // the server rejected the request
    SS_CANCELLED,
    SS_ERR_SAVE,      // a save couldn't be read or written
    SS_ERR_REDIRECT,  // the address points to another one (nearly always, to https)
} SsResult;

typedef struct {
    char repo[141], branch[64]; // with GitHub instead of a server: "user/repository"
    char host[64], device[17], acct[17];
    uint16_t port;
    bool tls;
    uint8_t key[32];
} SsConfig;

typedef struct {
    const SsConfig *cfg;
    char cn[33], sn[33];
    uint32_t count;
} SsSession;

// server.txt format: "SS1 https|http host port console account key\n"
//                    or  "GH1 user/repository branch console account\n" (see github.h)
bool ssConfigParse(SsConfig *c, const char *text, size_t len);
size_t ssConfigFormat(const SsConfig *c, char *out, size_t cap);
// "saves.mydomain.com" -> https; "192.168.1.10" -> http on 8380. It can be forced by
// putting http:// or https:// in front, and :port after it.
bool ssParseAddress(const char *text, SsConfig *c);
void ssFormatAddress(const SsConfig *c, char *out, size_t cap); // the opposite, in short form

// Web panel code -> identity.
SsResult ssPair(const char *address, const char *code, const char *name, SsConfig *out);
SsResult ssHello(SsSession *s, const SsConfig *cfg);
void ssClose(void); // the connection is reused between requests: close it when done

typedef bool (*SsSink)(void *ctx, const void *data, uint32_t len);
typedef struct {
    const char *method, *path;
    const char *text;       // body in memory, or...
    uintptr_t file;         // ...file opened with plOpenRead
    uint32_t len, maxReply;
    uint8_t sha[32];        // SHA-256 of the file; only with `file`
    SsSink sink;            // receives the body; don't use it until ssRequest returns SS_OK
    void *ctx;
} SsReq;
SsResult ssRequest(SsSession *s, const SsReq *r, int *status);
const char *ssResultText(SsResult r);
