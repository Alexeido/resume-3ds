// Who may touch which save and when. Shared by the notification thread and the worker.
#pragma once
#include <3ds.h>
#include "proto.h"

bool gateCanWrite(void);
bool gateTake(u64 tid, bool write); // reserves the save; meanwhile, the game doesn't start
void gateDrop(void);
bool gateCancelled(void);
bool gateTimeFor(u32 secs, bool up); // see plTimeFor
void gateServerAlive(void);  // it has answered: the waiting game can wait a little longer
SsResult gateTired(u64 tid, u32 version); // the error it gave last time, if trying again would be of no use; SS_OK: go ahead
void gateOutcome(u64 tid, u32 version, SsResult r);
u32 gateEpoch(void);         // changes every time an application opens or closes
FS_Archive gateSd(void);
u32 gatePlayed(u64 tid);      // when that game was last open; 0: not since turning the console on
int plBattery(void);         // 5 full ... 1 blinking red, 0 empty; -1 unknown
void plNetHold(void);         // with the lid closed: keep the Wi-Fi, which was leaving for StreetPass
void plNetLetGo(void);
bool plLidOpen(void);        // false: closed, or unknown
bool plSleepReply(bool stay); // "ready to sleep", or that it mustn't. false: it couldn't be said, try again
u32 plSaveMark(u64 tid);     // changes when the game saves; 0: unknown (common/savetime_3ds.c)
void newsPost(bool show);     // announces the latest change in the HOME menu, or forgets it
void newsHello(void);         // the very first notification, only once: it works, and this is what they look like
void logLine(const char *fmt, ...);
void logV(const char *fmt, __builtin_va_list ap);
