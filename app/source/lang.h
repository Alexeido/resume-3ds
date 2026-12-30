// The app's languages. The texts are written in Spanish in the code and looked up as they are drawn;
// the translations are in app/lang (see lang.py there).
#pragma once
#include <stdbool.h>

#define N(s) s // to be translated, but where a function can't be called: later it goes through T

typedef struct { const char *code, *name; } Lang;
#define LANG_COUNT 7
extern const Lang g_langs[LANG_COUNT];

const char *T(const char *s) __attribute__((format_arg(1)));
void langInit(void);    // the console's, or the one chosen before. Needs romfs, cfgu and the folder on the SD card
bool langSet(int i);    // -1: the console's
int langNow(void);      // index in g_langs
bool langAuto(void);
