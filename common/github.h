// A GitHub repository in place of a server. It answers the same requests as
// server/savesync_server.py (/v1/sync, /v1/save...), so the engine and the app can't tell the
// difference. In the repository:
//   index.txt             latest state of each game, and the consoles. Read on every pass
//   history/<TID>.txt     versions of a game, newest first
//   saves/<TID>/<n>.sspk  the saves (see pack.h)
//   library.txt, icons/   which games each console has installed, and their icons
// Every change is a single commit that GitHub only accepts if nobody made another since the
// index was read: two consoles can't overwrite each other, nor can a save lack its history.
// A small one goes in a single request; a big one, piece by piece (see commitPieces).
#pragma once
#include "net.h"
#include "plat.h"
#include "proto.h"

#define GH_TOKEN_FILE "/3ds/SaveSync/github.txt" // "app token refresh|-"

SsResult ghHello(const SsConfig *cfg);
SsResult ghRequest(SsSession *s, const SsReq *q, int *status);

// ---- Signing in and choosing a repository (common/github_app.c; app only) ----

typedef struct { char user[16], device[64]; uint32_t interval, expires; } GhLogin;
typedef enum { GH_WAIT, GH_YES, GH_EXPIRED, GH_DENIED } GhAnswer;
typedef struct { char name[141], branch[64]; bool closed; } GhRepo; // closed: private
#define GH_REPO_NAME "resume-3ds-saves" // the one the app creates
#define GH_REPO_OLD  "partidas-3ds"     // and the one 0.4.0 created: still used if it is there
SsResult ghLoginStart(const char *client, const char *scope, GhLogin *l); // scope: NULL for a GitHub App; `user` is what gets typed at github.com/login/device
SsResult ghLoginPoll(GhLogin *l, GhAnswer *a);         // don't call more often than l->interval
SsResult ghRepos(GhRepo *out, uint32_t cap, uint32_t *count); // the ones access was granted to
// With access to the whole account: the `prefer` repository if possible, or the user's
// GH_REPO_NAME, created as private if missing. status 200; or 301 if it was renamed.
SsResult ghAuto(const char *prefer, GhRepo *out, int *status);
// Sets up the repository if new and registers this console. `old`: who it already was, if it is the same.
SsResult ghJoin(const GhRepo *repo, const char *name, const SsConfig *old, SsConfig *out);

// ---- Internal: between github.c and github_app.c ----

extern const char *g_ghApi, *g_ghWeb; // the tests change them
extern uint16_t g_ghPort;
extern NetKind g_ghKind;

typedef struct { char *text; uint32_t len, cap; } GhText;
extern GhText g_ghIndex, g_ghHist;
extern char g_ghAccess[720], g_ghRefresh[720], g_ghClient[64];
extern uint32_t g_ghDate; // UTC time of the last response

typedef struct {
    const char *method, *path, *accept, *body;
    bool web; // github.com instead of api.github.com, and without a token
    bool anon; // api.github.com without a token: things that anybody can see
    bool once; // can only be asked once: once connected, don't cut it off or repeat it
    uint32_t len, maxReply;
    SsResult (*send)(void *ctx); // instead of `body`: sends `len` bytes with netSend
    void *sendCtx;
    SsSink sink; // only on 200 or 201
    void *ctx;
} GhCall;
SsResult ghCall(const GhCall *c, int *status);
SsResult ghFailed(int status); // what a status other than 200 means
bool ghLoadTokens(void); // before any ghCall that isn't part of a normal request
bool ghSaveTokens(void);
void ghSignOut(void); // deletes the permission from here. GitHub only lets it be revoked on its website

// JSON scanner: reports each single value, with its key and depth.
typedef struct GhJson {
    void (*on)(struct GhJson *j, const char *key, const char *value);
    void *ctx;
    int depth;
    bool inString, have;
    uint8_t esc;
    uint32_t len, uni;
    char key[32], str[720];
} GhJson;
SsResult ghDir(const char *path, void (*on)(GhJson *, const char *, const char *), void *ctx, int *status); // what is in a folder
SsResult ghBlob(const char *sha, SsSink sink, void *ctx, uint32_t max, int *status);
bool ghJson(void *json, const void *data, uint32_t len); // it is an SsSink
bool ghCollect(void *text, const void *data, uint32_t len); // another one: into a GhText

// A word without spaces: readable names in the file, "The+Legend+of+Zelda".
void ghWord(const char *utf8, char *out, size_t cap);
bool ghFromHex(const char *hex, char *word, size_t cap);
void ghToHex(const char *word, char *hex, size_t cap); // "-" if there is nothing
void ghPlain(const char *word, char *utf8, size_t cap);

typedef struct {
    uint64_t tid;
    uint32_t selected, version, file, size, created, saved; // file: the package that version uses
    char digest[65], dev[17], devName[80], design[32], name[250];
} GhGame;
typedef struct { uint32_t slot, seen; char id[17], name[80], design[32], hw[17]; } GhDevice; // hw: empty if unknown
typedef struct { uint32_t version, file, size, created, saved, pinned; char dev[17], devName[80], design[32], digest[65]; } GhVersion;
const char *ghNext(const GhText *t, const char *line); // next line; NULL to start and at the end
bool ghGameParse(const char *line, GhGame *g);
bool ghDeviceParse(const char *line, GhDevice *d);
bool ghVersionParse(const char *line, GhVersion *v);
bool ghFind(uint64_t tid, GhGame *g); // false: not there; left empty with its tid
bool ghPut(const GhGame *g);
bool ghDevice(const char *id, GhDevice *d);
bool ghPutDevice(const GhDevice *d);
void ghDropDevice(uint32_t slot);
bool ghMarkRemoved(const char *id); // so that it signs itself out the next time it connects
bool ghPutVersion(const GhVersion *v); // new, at the front; or changes the existing one

typedef struct { char path[48]; const void *data; uint32_t len; PlFile file; bool del; const char *digest; } GhChange; // digest: of a save, if known
#define GH_CHANGES 24
typedef struct {
    GhChange change[GH_CHANGES];
    uint32_t count;     // 0: nothing to change
    int status, tries;  // status: what gets answered; if it isn't 200 nothing is saved
    SsResult result;
    char message[200];
} GhPlan;
GhChange *ghChange(GhPlan *p, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
bool ghChangeIndex(GhPlan *p); // the index as it is in memory; once, and last
// Prepares the changes on the in-memory index and saves them; if another console gets there
// first, reads and prepares again.
SsResult ghEdit(void (*plan)(void *ctx, GhPlan *p), void *ctx, int *status);
SsResult ghLoad(bool fresh);                                  // the index
SsResult ghGet(const char *path, SsSink sink, void *ctx, uint32_t max, int *status);
SsResult ghLoadHistory(uint64_t tid, uint32_t version);       // version 0: none
// Writes the new version `v` to the history and the index, and removes the surplus ones.
bool ghAddVersion(GhPlan *p, GhGame *g, const GhVersion *v);
void ghForget(void);                                          // the in-memory index is no longer valid
void ghUse(const SsConfig *cfg);
// Things only the app asks for. The module doesn't include it: it answers 404.
SsResult ghAppRequest(const SsConfig *cfg, const SsReq *q, int *status);
