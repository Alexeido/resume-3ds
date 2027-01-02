// What the engine needs from the platform. There are two versions: the console's
// (sysmodule/source/plat_3ds.c) and the tests' (tests/plat_host.c).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include "proto.h"

typedef uintptr_t PlFile;
typedef uint64_t PlSave;
typedef uintptr_t PlDir;

typedef enum {
    PL_OK,
    PL_NOSAVE, // there is no save (or the game isn't installed)
    PL_BUSY,   // the game is open or opening, or it isn't safe to write right now
    PL_ERR,
} PlStatus;

#define PL_NAME_MAX 262
typedef struct {
    uint16_t name[PL_NAME_MAX]; // UTF-16 ending in 0
    bool isDir;
    uint32_t size;
} PlDirEnt;

// The dimensions the game created its save with. files = 0: unknown.
typedef struct { uint32_t dirs, files; bool dup; } PlFormat;

// ---- SD card (ASCII paths) ----
bool plExists(const char *path);
bool plOpenRead(const char *path, PlFile *f, uint32_t *size);
bool plOpenWrite(const char *path, PlFile *f);                 // creates or empties
bool plRead(PlFile f, uint32_t off, void *buf, uint32_t len);  // all or nothing
bool plWrite(PlFile f, uint32_t off, const void *buf, uint32_t len);
bool plClose(PlFile f);                                        // false if it couldn't be flushed
bool plDelete(const char *path);
bool plRename(const char *from, const char *to);               // replaces `to`

// ---- Save. While it is open, the game can't start ----
bool plCanWrite(void);                                         // false: none can be written right now
// Reserves the save for a whole write (copy, write, verify and, if needed, roll
// back) without the game being able to slip in between.
PlStatus plHold(uint64_t tid);
void plRelease(void);
PlStatus plSaveOpen(uint64_t tid, bool write, PlSave *s);  // write: only with plHold
PlFormat plSaveFormat(PlSave s);
// Creates an empty save for a game that has never been opened; only with plHold. PL_NOSAVE:
// not possible, or what is on the SD card isn't an unused slot.
PlStatus plSaveCreate(uint64_t tid, PlFormat f);
bool plSaveUnused(uint64_t tid);
void plSaveClose(PlSave s);                                    // discarded without a commit
bool plSaveCommit(PlSave s);
// The save may be a folder of the SD card (common/folder.h): then this also shows files that are not from it.
bool plSaveDirOpen(PlSave s, const uint16_t *path, PlDir *d);
int plSaveDirNext(PlDir d, PlDirEnt *e);                       // 1 there is one, 0 end, -1 error
void plSaveDirClose(PlDir d);
bool plSaveFileOpen(PlSave s, const uint16_t *path, bool create, uint32_t size, PlFile *f);
bool plSaveMkdir(PlSave s, const uint16_t *path);
bool plSaveRemove(PlSave s, const uint16_t *path, bool isDir); // folders: with their contents
bool plSecureGet(uint64_t tid, bool *has, uint64_t *value);
bool plSecureSet(uint64_t tid, bool has, uint64_t value);

// ---- Everything else ----
uint32_t plNow(void);                                          // seconds since 1970 according to the console's clock, which says whatever the user wants
// Date of the file, by the same clock; 0: unknown. The console may leave it as it was when the game
// saves, so it only says that the save is at least that new.
uint32_t plSaveTime(uint64_t tid);
int plFolderFiles(uint64_t tid);                               // only for those in common/folder.h: how many files the save has; -1: unknown
uint32_t plPlayed(uint64_t tid);                               // when the game was last seen open since turning the console on; 0: it wasn't
// Things only the user can sort out: shown as a notification in the HOME menu.
typedef enum { PL_NEWS_CHOOSE, PL_NEWS_OPEN, PL_NEWS_PAIR, PL_NEWS_LUMA /* tid: which version */ } PlNewsKind;
void plNews(uint64_t tid, PlNewsKind kind);
void plMoved(void);                                            // a save has been uploaded or downloaded
// The notification light. BUSY stays on by itself: after it there is always one of the others.
typedef enum { PL_LIGHT_OFF, PL_LIGHT_BUSY, PL_LIGHT_DONE } PlLight;
void plLight(PlLight what);
bool plTitleName(uint64_t tid, char *out, uint32_t cap);       // UTF-8; false if not installed
bool plNetUp(void);                                            // false if there is no connection
void plNetDown(void);
void plServerAlive(void);                                      // the server has answered: it is worth waiting for
// A game that failed a while ago and where nothing has changed: its error, and it is skipped. SS_OK: go ahead.
SsResult plTired(uint64_t tid, uint32_t version);
void plOutcome(uint64_t tid, uint32_t version, SsResult r);    // how it went: SS_OK, or an error of that game alone
uint32_t plAppEpoch(void);                                     // changes every time an application is opened
// Is this a good moment for an upload, or a download, of about `secs` (0: unknown)? false: it is left for later.
bool plTimeFor(uint32_t secs, bool up);
bool plCancelled(void);                                        // there is something more urgent, or time is up
void plRandom(uint8_t out[32]);                                // unpredictable: the TLS keys come from here
void plLog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
