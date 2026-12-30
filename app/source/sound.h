// The sounds of the buttons. The recordings are in app/art/sounds.
#pragma once
#include <3ds.h>

// In the order of Snd; the names are those of the files.
#define SOUNDS(X) \
    X(MOVE1, "move1") X(MOVE2, "move2") X(MOVE3, "move3") X(MOVE4, "move4") \
    X(OPEN, "open") X(BACK, "back") X(TAB1, "tab1") X(TAB2, "tab2") X(ON, "on") X(OFF, "off") \
    X(ASK, "ask") X(SYNC, "sync") X(DONE, "done") X(WARN, "warn") X(BAD, "bad")
#define X(id, file) SND_##id,
typedef enum { SOUNDS(X) SND_COUNT, SND_NONE } Snd;
#undef X

void soundStart(void);   // unless they are turned off in the settings
void soundStop(void);
void soundPlay(Snd s);   // MOVE1 and TAB1 take turns with their variants
bool soundOn(void);      // the setting
bool soundSet(bool on);  // changes it; false if the SD card can't be written
bool soundNoDsp(void);   // as musicNoDsp
