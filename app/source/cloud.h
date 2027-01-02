// What the app asks the server, on a separate thread so the screen never freezes.
#pragma once
#include <3ds.h>
#include "engine.h"
#include "github.h"

#define HISTORY_MAX 80 // last 30 + 50 pinned

typedef struct { u32 version, time, size, pinned, saved; char device[24]; int design; } SaveVersion;

typedef enum { JOB_NONE, JOB_PAIR, JOB_TEST, JOB_HISTORY, JOB_RESTORE, JOB_PIN, JOB_OVERVIEW, JOB_ICONS, JOB_ME, JOB_ADOPT /* name: id of the console it was */, JOB_REMOVE /* name: id of the one to remove */, JOB_CLOCK, JOB_GHLOGIN /* on: whole account */, JOB_GHREPOS, JOB_GHJOIN, JOB_UPLOOK /* on: the user asked for it */, JOB_UPGET, JOB_LUMA /* name: its version. on: it has our pm */, JOB_REPORT /* addr: version and console. made: number of the issue */ } JobKind;
typedef struct {
    JobKind kind;
    SsConfig cfg;                      // filled in by PAIR; used by the others
    char addr[96], code[24], name[24]; // PAIR
    u64 tid;
    u32 version, parent, on;           // RESTORE, PIN
    SsResult result;
    int status;                        // HTTP: 200, 404, 409...
    u32 made;                          // RESTORE: new version
    char user[24];                     // TEST
    char why[400];                     // if result is a network error: explained for the user
    char *library;                     // OVERVIEW and ICONS: gamesLibrary(); freed by the thread
    const char *design;                // ME, along with name
    GhRepo repo;                       // GHJOIN, along with name; cfg takes the previous one in and gives the new one out
} Job;

extern SaveVersion g_history[HISTORY_MAX]; // HISTORY and PIN, newest first
extern u32 g_historyCount;
void netRelease(void);                 // when leaving the app
extern char g_overview[192 * 1024]; // OVERVIEW: for gamesMerge
extern u32 g_overviewLen;
extern char g_hw[17];           // OVERVIEW: fingerprint of this console for this account; empty if unknown
extern char g_ghCode[16];       // GHLOGIN: what has to be typed on github.com; empty until it arrives
#define GH_REPOS 20
extern GhRepo g_ghRepos[GH_REPOS]; // GHLOGIN and GHREPOS
extern u32 g_ghRepoCount;

bool jobStart(const Job *j);    // false if one is already running or there is no memory
bool jobRunning(void);
void jobCancel(void);           // finish as soon as possible, with SS_CANCELLED
bool jobFinished(Job *out);     // true only once, when it finishes
void jobWait(void);
bool iconPublic(const SsConfig *cfg, u64 tid); // nobody has to upload it
bool iconCheckDue(void);        // it has been a day since the public ones were last seen
bool jobIcon(u64 *tid);         // the icon of this game, on another console, has just arrived on the SD card
