// Who may touch which save and when. Shared by the notification thread and the worker.
#pragma once
#include <3ds.h>

bool gateCanWrite(void);
bool gateTake(u64 tid, bool write); // reserves the save; meanwhile, the game doesn't start
void gateDrop(void);
bool gateCancelled(void);
void gateServerAlive(void);  // it has answered: the waiting game can wait a little longer
u32 gateEpoch(void);         // changes every time an application opens or closes
FS_Archive gateSd(void);
extern u32 g_readMs;          // how long the last save read was open
int plBattery(void);         // 5 full ... 1 blinking red, 0 empty; -1 unknown
void newsPost(bool show);     // announces the latest change in the HOME menu, or forgets it
void logLine(const char *fmt, ...);
void logV(const char *fmt, __builtin_va_list ap);
