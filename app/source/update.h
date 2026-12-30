// New versions of the app, from the releases of its repository on GitHub.
#pragma once
#include <3ds.h>
#include "engine.h"

extern char g_newVersion[16];         // the one that can be installed; empty if there is none
extern volatile u32 g_upDone;         // bytes, while it downloads

void updateInit(const char *self);    // argv[0]
bool updatePossible(void);            // false if it is not known which file would have to be replaced
SsResult updateLook(int *status);     // fills in g_newVersion
SsResult updateGet(int *status);      // downloads it, checks it and, if it is the .cia, installs it. 200: done
SsResult updateLuma(const char *version, u32 *same, int *status); // whether that Luma has the same pm as the last one Resume knows
bool updateRestarts(void);            // it can open itself again; otherwise, from the Homebrew Launcher
void updateFinish(void);              // on the way out, with romfs closed: puts the .3dsx in place
