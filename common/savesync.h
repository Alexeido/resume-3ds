// Things shared by the app and the sysmodule.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// 00040130 = sysmodule, 5A5C = our ID, 02 = NATIVE_FIRM
#define SS_MODULE_TID   0x00040130005A5C02ULL
#define SS_MODULE_CXI   "/luma/sysmodules/00040130005A5C02.cxi"
#define SS_CLOCK_TID    0x00040130005A5E02ULL // the clock, separate (clock/)
#define SS_CLOCK_CXI    "/luma/sysmodules/00040130005A5E02.cxi"
#define SS_APP_TID      0x00040000005A5D00ULL // our app installed as a .cia
#define SS_PM_CXI       "/luma/sysmodules/pm.cxi"

#define SS_DIR          "/3ds/SaveSync"
#define SS_GAMES_FILE   SS_DIR "/games.txt"    // selected games, one Title ID per line
#define SS_LOG_FILE     SS_DIR "/log.txt"
#define SS_LOG_OLD      SS_DIR "/log.old.txt"
#define SS_REPORT_FILE  SS_DIR "/report.txt"   // the issue where this console has already reported a problem: "number version, model"
#define SS_ABOUT_FILE   SS_DIR "/about.txt"    // version of the app and model of the console, for the log: the app writes it
#define SS_DISABLE_FILE SS_DIR "/disabled"     // if it exists, the sysmodule exits on its own

#define SS_NOLIVE_FILE  SS_DIR "/live.off"     // if it exists, nothing is uploaded while playing or on closing the lid

#define SS_LIGHT_FILE   SS_DIR "/light.txt"    // the notification light of this console: see light.h
#define SS_LANG_FILE    SS_DIR "/lang.txt"     // language of the app and of the notifications: "en", or "en auto" if it is the console's
#define SS_ALL_FILE     SS_DIR "/all.txt"      // if it exists, official games are selected on their own; the ones already seen, one per line
#define SS_LUMA_FILE    SS_DIR "/luma.txt"     // the Luma that the user has already been told about
#define SS_HELLO_FILE   SS_DIR "/hello.txt"    // the first notification has already been sent
#define SS_SYNCED_FILE  SS_DIR "/games.synced" // the list as it was left on the server
#define SS_CONFIG_FILE  SS_DIR "/server.txt"   // server, port and identity of the console
#define SS_STATE_DIR    SS_DIR "/state"        // one file per game
#define SS_REQ_DIR      SS_DIR "/req"          // what the user asks for in the app
#define SS_BACKUP_DIR   SS_DIR "/backups"      // backup made before each download
#define SS_TMP_DIR      SS_DIR "/tmp"
#define SS_JOURNAL_FILE SS_DIR "/restore.txt"  // exists while a save is being written

#define SS_ICONDB_FILE  SS_DIR "/icons/3dsdb.txt" // when the public icons were last there
#define SS_ICON_DIR     SS_DIR "/icons"        // icons of games that aren't installed here
#define SS_CLOUD_FILE   SS_DIR "/cloud.txt"    // the last thing seen of the account, to show it when offline
#define SS_FIRST_FILE   SS_DIR "/first.txt"    // if it exists, the official ones have never been all uploaded yet
#define SS_SEEN_FILE    SS_DIR "/seen.txt"     // how far the news have been seen
#define SS_BACK_FILE    SS_DIR "/recover.txt"  // setup is recovering a console that was already in the account
#define SS_ASKED_FILE   SS_DIR "/update.txt"   // the new version of the app that has already been offered
#define SS_CLOCK_FILE   SS_DIR "/clock.txt"    // city, if the clock is enabled
#define SS_CLOCK_NOW    SS_DIR "/clock.now"    // the app asks for the time now
#define SS_CLOCK_LAST   SS_DIR "/clock.last"   // result of the last time

#define SS_MAX_GAMES    256
// What FS answers when opening a save the game hasn't created yet: it doesn't exist, isn't
// formatted, or is only the space reserved on install (0xC8A04555, seen on a console: the
// whole file set to FF except the header). With <3ds.h>.
#define SS_NO_SAVE(res) (R_SUMMARY(res) == RS_NOTFOUND || R_DESCRIPTION(res) == 340 || R_DESCRIPTION(res) == 341)
#define SS_LINE_LEN     17 // 16 digits + '\n'
#define SS_GAMES_MAX_BYTES 8192

typedef struct {
    uint32_t count;
    uint64_t ids[SS_MAX_GAMES];
} SsGameList;

// Regular games only: leaves out the camera, settings, updates, DLC and DSiWare.
static inline bool ssIsGameTitle(uint64_t tid) { return (tid >> 32) == 0x00040000u && tid != SS_APP_TID; }
bool ssIsOfficial(uint64_t tid);                   // released by Nintendo, going by its number: just to tell the user

bool ssListContains(const SsGameList *list, uint64_t tid);
bool ssListAdd(SsGameList *list, uint64_t tid);    // false if it is full or not a game
void ssListRemove(SsGameList *list, uint64_t tid);
// Ignores empty lines, comments (#) and lines that aren't a game's Title ID.
void ssListParse(SsGameList *list, const char *text, size_t len);
// Returns the bytes written, or 0 if it doesn't fit.
size_t ssListFormat(const SsGameList *list, char *out, size_t cap);
bool ssParseTid(const char *s, size_t len, uint64_t *out); // exactly 16 hex digits
void ssFormatTid(uint64_t tid, char out[17]);

// ---- Sysmodule port (IPC) ----
#define SS_PORT "SaveSync"
// 1 Prelaunch: [tid_lo, tid_hi] -> [res, 1 = wait / 0 = go ahead]. Called by the modified pm.
// 2 AppSync:   []               -> [res]. Sync now; the app keeps the session open.
// 3 Status:    []               -> [res, busy, completed passes, last SsResult, hook]
// 4 Reload:    []               -> [res]. The app has changed the list.
// 5 Progress:  []               -> [res, fin, tid, doing, bytes, size, 8 x (tid, status)]: see SsProgress in engine.h
// 6 Stop:      []               -> [res]. The user doesn't want to wait any longer.
#define SS_CMD_PRELAUNCH 1
#define SS_CMD_APPSYNC   2
#define SS_CMD_STATUS    3
#define SS_CMD_RELOAD    4
#define SS_CMD_PROGRESS  5
#define SS_CMD_STOP      6
#define SS_PM_QUERY      0x5353 // extra pm:dbg command: "I am SaveSync's pm"
