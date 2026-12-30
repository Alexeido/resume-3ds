// Background music: two songs that take turns.
#pragma once
#include <3ds.h>

void musicStart(void);   // unless it is turned off in the settings
void musicStop(void);
bool musicOn(void);      // the setting
bool musicSet(bool on);  // changes it; false if the SD card can't be written
bool musicNoDsp(void);   // the console's sound program isn't on the SD card, so there is no sound
