#include "lang.h"
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "games.h"
#include "ui.h"

const Lang g_langs[LANG_COUNT] = {{"en", "English"}, {"es", "Español"}, {"fr", "Français"}, {"de", "Deutsch"}, {"it", "Italiano"}, {"pt", "Português"}, {"ja", "日本語"}};
#define SPANISH 1 // as it is in the code

// romfs:/lang/xx.bin: how many, then hash and offset of each one, by hash, and then the texts.
typedef struct { u32 hash, at; } Entry;
static struct { u32 count; Entry e[]; } *s_data;
static int s_now = SPANISH;
static bool s_auto = true;

const char *T(const char *s)
{
    if (!s_data || !*s) return s;
    u32 h = 2166136261u, a = 0, b = s_data->count;
    for (const u8 *p = (const u8 *)s; *p; p++) h = (h ^ *p) * 16777619u;
    while (a < b) {
        u32 m = (a + b) / 2;
        if (s_data->e[m].hash == h) return (const char *)s_data + s_data->e[m].at;
        if (s_data->e[m].hash < h) a = m + 1; else b = m;
    }
    return s;
}

static int ofConsole(void)
{
    static const u8 map[] = {6, 0, 2, 3, 4, 1, 0, 0, 0, 5, 0, 0}; // the ones there isn't a translation for, in English
    u8 l = 1;
    CFGU_GetSystemLanguage(&l);
    return l < sizeof(map) ? map[l] : 0;
}

static void load(int i)
{
    char path[40];
    void *data = NULL;
    snprintf(path, sizeof(path), "romfs:/lang/%s.bin", g_langs[i].code);
    FILE *f = i == SPANISH ? NULL : fopen(path, "rb");
    if (f) {
        fseek(f, 0, SEEK_END);
        long n = ftell(f);
        rewind(f);
        data = n > 0 ? malloc(n) : NULL;
        if (data && fread(data, 1, n, f) != (size_t)n) { free(data); data = NULL; }
        fclose(f);
    }
    // What was drawn or kept from the previous one may still be in use: a few KB, and it is hardly ever changed.
    s_data = data;
    s_now = i;
}

// The module reads the first word, for its notifications.
static bool save(void)
{
    char now[16], was[16] = "";
    int n = snprintf(now, sizeof(now), "%s%s\n", g_langs[s_now].code, s_auto ? " auto" : "");
    FILE *f = fopen(SD(SS_LANG_FILE), "r");
    if (f) { was[fread(was, 1, sizeof(was) - 1, f)] = '\0'; fclose(f); }
    return strcmp(was, now) == 0 || writeAtomic(SD(SS_LANG_FILE), now, n);
}

void langInit(void)
{
    char code[8] = "", how[8] = "";
    int i = -1;
    FILE *f = fopen(SD(SS_LANG_FILE), "r");
    if (f) {
        if (fscanf(f, "%7s %7s", code, how) == 1) for (int k = 0; k < LANG_COUNT; k++) if (strcmp(code, g_langs[k].code) == 0) i = k;
        fclose(f);
    }
    s_auto = i < 0;
    load(s_auto ? ofConsole() : i);
    save();
}

bool langSet(int i)
{
    s_auto = i < 0;
    load(s_auto ? ofConsole() : i);
    return save();
}

int langNow(void) { return s_now; }
bool langAuto(void) { return s_auto; }
