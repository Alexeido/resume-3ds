// Decides what to do with each save. Portable: tested on the PC against the real server.
#pragma once
#include "proto.h"
#include "savesync.h"

typedef enum {
    ST_NONE = '-',
    ST_OK = 'O',        // same as in the cloud
    ST_UPLOAD = 'U',    // still to be uploaded
    ST_DOWNLOAD = 'D',  // there is a newer one in the cloud; still to be downloaded
    ST_CONFLICT = 'C',  // both changed: the user decides
    ST_FRESH = 'F',     // like C, but the game has only just created the local one: downloading is the normal choice
    ST_NOSAVE = 'N',    // there is a save in the cloud, but the game was never opened here and it couldn't be created
    ST_ERROR = 'E',
} SsStatus;

typedef struct {
    uint32_t base;      // last server version this console had (0: none)
    uint8_t digest[32]; // and its fingerprint
    SsStatus status;
    uint32_t remote;    // last version seen on the server
    uint32_t backups;   // backups made; the last one is <TID>-<backups>
    char device[24];    // who uploaded `remote`
} SsGameState;

static inline bool ssIsConflict(SsStatus s) { return s == ST_CONFLICT || s == ST_FRESH; }

// `acct` NULL: don't check which account it belongs to (for the app). false = no state.
bool ssStateParse(SsGameState *g, const char *acct, const char *text, size_t len);
size_t ssStateFormat(const SsGameState *g, const char *acct, char *out, size_t cap);
bool ssWord(const char **p, const char *end, char *out, size_t cap);
bool ssNumber(const char **p, const char *end, uint32_t *v);
bool ssDeviceName(const char **p, const char *end, char out[24]);
void ssGamePath(char *out, size_t cap, const char *dir, uint64_t tid, const char *ext);

// Finishes a write left halfway by a power cut. Call it before anything else.
SsResult ssRecover(void);
// only = 0: all selected games. *pending: something is still to be done.
SsResult ssSync(uint64_t only, bool *pending);

// Uploads the save of the game being played, which is only read. Whatever isn't a plain upload
// (a newer one in the cloud, a conflict, an empty save) is left for when the game closes.
// paused: the game is stopped and can't be saving meanwhile.
typedef enum { LIVE_SAME, LIVE_UPLOADED, LIVE_LATER, LIVE_MOVING, LIVE_UNREADABLE, LIVE_SLOW /* plTimeFor said no */ } SsLive;
SsResult ssLive(uint64_t tid, bool paused, SsLive *what);

// What the current pass is doing, to show it. Written by its thread and read from any other. `tid` is the low half
// of the Title ID (the high one is always the same), 0 if none; and `last` are the games it has just finished,
// that is, those for which there was something to do. `fin` never goes back: number n is in last[n % 8].
typedef enum { DOING_LOOK, DOING_UP, DOING_DOWN } SsDoing;
typedef struct {
    uint32_t fin, tid, doing, size;
    struct { uint32_t tid, status; } last[8];
} SsProgress;
extern volatile SsProgress g_ssNow; // and g_ssMoved

uint32_t ssRate(void);     // bytes per second of the last big upload; 0: there hasn't been any
uint32_t ssSendLeft(void); // about how many seconds are left of the current one; 0: none, or unknown. From any thread

#ifdef SS_PC
// Puts a package in place of the save (or creates it), with its copy and its checks. pc/ only: importing.
SsResult ssPut(uint64_t tid, const char *pack);
#endif
