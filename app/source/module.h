// Install, start and talk to the sysmodules.
#pragma once
#include <3ds.h>
#include "proto.h"

extern bool g_running, g_autoOn;

void moduleRefresh(void);
bool moduleRunning(void);
bool moduleUpdate(void);                    // true if what is running is not what this app brings: a reboot is needed
bool moduleStart(char *msg, size_t cap);   // msg: what happened, to show it
typedef enum { LUMA_NONE, LUMA_OLD, LUMA_FITS, LUMA_NEW } LumaFit;
LumaFit lumaFit(char text[16], char last[16]); // whether autostart works with the Luma that is running, its number, and up to which one it works
SsResult lumaCheckThis(bool *same, int *status); // asks GitHub about the one that is running, if it is newer than the ones known
bool lumaAccept(void);                     // and from then on it is one of the ones that work
bool pmAway(void);                         // autostart turned itself off because Luma changed
bool moduleSetAuto(char *msg, size_t cap); // toggles autostart
void moduleReload(void);                   // the list or the server have changed

// Start the module and talk to it, on a separate thread: if it doesn't answer, the app keeps going.
typedef enum { MOD_NONE, MOD_BUSY, MOD_DONE, MOD_STUCK } ModState;
typedef struct { bool sync, ok; SsResult result; char msg[400]; } ModReply;
bool moduleAsk(bool sync);                 // sync: also ask for a pass and wait for it to finish
ModState modulePoll(ModReply *out);        // MOD_DONE and MOD_STUCK come out only once
typedef struct { u32 fin, tid, doing, moved, size; struct { u32 tid, status; } last[8]; u32 base; } ModNow; // SsProgress; base: fin before the pass
bool moduleNow(ModNow *out);               // false: there is no pass, or the module is an older one that doesn't tell
void moduleStop(void);                     // cancel the pass: it ends soon, as usual
void moduleLeave(void);                    // stop waiting

// The clock, which is another sysmodule (clock/).
int clockCity(void);                               // index in tzCities; -1: disabled
bool clockSet(int city, char *msg, size_t cap);    // -1 removes it
bool clockNow(char *msg, size_t cap);              // starts it; check the result with clockLast
bool clockLast(u32 *when, s32 *off, bool *ok);     // off: how many seconds it was behind
bool lumaPlugins(char *which, size_t cap); // are there plugins, and turned on? For the report: which games they are for
