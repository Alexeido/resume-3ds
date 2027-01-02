// The games (installed here or only on other consoles), the account's consoles and the news.
#pragma once
#include <3ds.h>
#include <citro2d.h>
#include "engine.h"

#define SD(path) "sdmc:" path
#define ICON_BYTES (48 * 48 * 2)
#define MAX_DEVICES 32

typedef enum { SAVE_NO, SAVE_YES, SAVE_UNKNOWN } SaveState;
typedef struct {
    bool known, selected, icon;       // is in the account; selected in it; its icon too
    u32 version, created, saved;      // latest save; dates in local time, 0 = unknown
    char dev[17], device[24];         // which console uploaded it
    int design;
    u32 where;                        // which consoles have it installed: one bit per g_devices index
} Cloud;
typedef struct {
    u64 id;
    char name[160];
    bool installed;
    SaveState save;
    u32 saved;                        // date of the local save; 0 = unknown
    bool played;                      // it comes from the activity log: the save can't be newer than that
    SsGameState st;
    Cloud cloud;
    C3D_Tex tex;
    bool icon;
    bool pick;                        // first-time setup: selected
    u8 keep;                          // and which save stays: KEEP_*
    float pop;                        // how far its mark has come out on the progress screen, 0 to 1
    bool looked;             // its icon has been looked for on the SD card
    u8 pass;                          // in the pass under way: PASS_*
} Title;
enum { KEEP_NONE, KEEP_LOCAL, KEEP_CLOUD };
enum { PASS_OUT, PASS_WAIT, PASS_DONE };

typedef struct { char id[17], name[24], hw[17]; int design; u32 seen; } Device;
typedef struct { u64 tid; int device; } News; // tid 0: new console

extern Title *g_titles;
extern u32 g_count;
extern u32 g_official;                 // how many are official: they come first
extern SsGameList g_sel;
extern SsConfig g_cfg;
extern bool g_paired;
extern Device g_devices[MAX_DEVICES];
extern u32 g_deviceCount;
extern volatile bool g_closing;        // the app has been closed while it was still reading: leave it there
extern int g_me;                      // index of this console, -1 if unknown
extern News g_news[40];
extern u32 g_newsCount, g_newsSince;  // since 0: it is the first time

void gamesLoad(void (*progress)(u32 done, u32 total)); // can go in another thread
void gamesReadStates(void);  // the SD part of gamesLoadStates, for another thread
void gamesUseStates(void);   // and the rest
void gamesLoadIcons(void);   // from the SD card, those of games that are not here
bool gamesNextIcon(void);    // the same little by little: once per frame, until it returns false
void gamesWait(void);        // for what is still being written
void gamesFree(void);
void gamesSort(void);
Title *gamesFind(u64 tid);
void gamesDrawIcon(const Title *t, float x, float y, float size, bool faded);
bool gamesLoadSelection(void);
bool gamesSaveSelection(void);
// "All the official ones": selects those installed that it hasn't seen before, so that one deselected
// by hand stays that way. `start`: turns it on, and takes them all. Returns how many, or -1 on error.
int gamesSelectOfficial(bool start);
bool gamesAllOfficial(void);
bool gamesNotAll(void);      // new ones are no longer selected on their own
// The first upload of all of them has been cancelled: the option goes off, and only those that already have
// something in the cloud stay selected. Returns how many; -1 on error.
int gamesDropOfficial(void);
u32 gamesOfficialHere(void); // how many are installed
bool gamesToggle(Title *t, const char **error);
void gamesLoadStates(void);
void gamesLoadState(Title *t); // only one: each is a file on the SD card
char *gamesLibrary(void);             // what is installed, for the server. Must be freed
bool gamesMerge(const char *text, size_t len); // response of /v1/overview
void gamesLoadCloudFile(void);
void gamesForgetCloud(void); // no account: neither its games nor its consoles
void newsUpdate(void);                // compares with what was seen last time and writes it down
u32 gamesOf(int device);             // how many of its games have a save in the cloud
u8 gamesNewest(const Title *t);       // KEEP_NONE if there is no way to know
void configLoad(void);
bool configSave(const SsConfig *c);
u32 localNow(void);
bool writeAtomic(const char *path, const void *data, size_t len); // temporary file, then rename
bool gamesIconsMissing(void);
void gamesIconHere(u64 tid); // it has just been saved in SS_ICON_DIR
bool readIcon(u64 tid, u16 out[48 * 48]); // of the installed game; can be called from another thread
static inline bool gamesChosen(const Title *t) { return ssListContains(&g_sel, t->id); }
