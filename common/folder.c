#include "folder.h"
#include <stddef.h>
#include <string.h>

// All of them by EstebanPdN (https://github.com/EstebanPdN). The paths come from the released files.
static const SsFolder s_folders[] = {
    // Twilight Princess 3D
    {0x000400000D051000ULL, "/3ds/zeldatp", {"USA/Card A/01-GZ2E-gczelda2.gci", "EUR/Card A/01-GZ2P-gczelda2.gci", "JAP/Card A/01-GZ2J-gczelda2.gci"}},
    // Wind Waker 3D
    {0x000400000D053000ULL, "/3ds/WindWaker", {"USA/Card A/01-GZLE-gczelda.gci", "EUR/Card A/01-GZLP-gczelda.gci", "memorycard.gci", "memorycard-pal.gci"}},
    // Zelda 3DS (A Link to the Past): a folder for each ROM; "ref" is not from the player
    {0x0004000005A13E00ULL, "/3ds/Zelda 3DS", {"!saves/ref/**", "saves/**"}},
    // The Minish Cap 3DS: each region and each named profile, and what the extra buttons hold
    {0x0004000005A22D00ULL, "/3ds/The Minish Cap 3DS", {"tmc*.sav", "tmc.softslots"}},
    // Super Mario 64 3DS: the name has changed from one version to another
    {0x000400000F536500ULL, "/3ds/sm64ds", {"native-test.sav", "user-test.sav", "game.sav", "save.sav"}},
    // Mario Kart 64 3DS: progress, and ghosts
    {0x0004000005A27000ULL, "/3ds/MK64", {"eeprom.bin", "controller-pak.bin"}},
    // Starwing 3DS
    {0x0004000005F58B00ULL, "/3ds/Starwing", {"starfox-ex*.srm", "autosave-*.bin"}},
    // Legend of Doom 3DS
    {0x0004000005A2D000ULL, "/3ds/legend-of-doom", {"saves/**"}},
    // Mutiny 3DS
    {0x000400000F4D1100ULL, "/3ds/mutiny", {"mutiny.sav"}},
    // Worms 3DS: a memory card
    {0x000400000F3D5700ULL, "/3ds/worms3ds", {"card/*"}},
    // Red Viper Color: next to each ROM
    {0x000400000FE7CB00ULL, "/vb", {"*.ram", "*/*.ram"}},
};

const SsFolder *ssFolder(uint64_t tid)
{
    for (size_t i = 0; i < sizeof(s_folders) / sizeof(*s_folders); i++) if (s_folders[i].tid == tid) return &s_folders[i];
    return NULL;
}

static bool same(uint16_t a, char b)
{
    if (a >= 'A' && a <= 'Z') a += 32;
    if (b >= 'A' && b <= 'Z') b += 32;
    return a == (uint8_t)b;
}

// `lead`: a folder on the way to something that matches.
static bool match(const char *p, uint16_t *s, bool lead)
{
    for (;;) {
        s++; // the slash
        if (strcmp(p, "**") == 0) return true;
        size_t n = 0, m = strcspn(p, "/"), star = strcspn(p, "*");
        while (s[n] && s[n] != '/') n++;
        size_t head = star < m ? star : m, tail = star < m ? m - star - 1 : 0;
        if (star < m ? n < head + tail : n != m) return false;
        for (size_t i = 0; i < head; i++) if (!same(s[i], p[i])) return false;
        for (size_t i = 1; i <= tail; i++) if (!same(s[n - i], p[m - i])) return false;
        for (size_t i = 0; i < head; i++) s[i] = (uint8_t)p[i];
        for (size_t i = 1; i <= tail; i++) s[n - i] = (uint8_t)p[m - i];
        s += n;
        p += m;
        if (!*s) return lead ? *p == '/' : !*p;
        if (!*p) return false;
        p++;
    }
}

static bool any(const SsFolder *f, uint16_t *path, bool lead)
{
    bool yes = false;
    if (path[0] != '/') return false;
    for (size_t i = 0; i < sizeof(f->files) / sizeof(*f->files) && f->files[i]; i++) {
        const char *p = f->files[i];
        if (*p != '!') yes |= match(p, path, lead);
        else if (match(p + 1, path, false)) return false;
    }
    return yes;
}

bool ssFolderHas(const SsFolder *f, uint16_t *path) { return any(f, path, false); }
bool ssFolderLeads(const SsFolder *f, uint16_t *path) { return any(f, path, true); }
