// plSaveUnused decides whether a save can be formatted: it can't afford to be wrong.
// With files on the command line, says for each one whether it is unused.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <3ds.h>
#include "plat.h"

static const char *s_path;
static FILE *s_f;
static char s_asked[400];

// An SD card with some folders: what is in them, and when it was saved (seconds after 2000; a slash at the end: folder).
static const struct { const char *dir, *name; u32 when; } s_card[] = {
    {"/3ds/zeldatp", "data.twilight", 900000009}, {"/3ds/zeldatp", "EUR/", 0}, {"/3ds/zeldatp", "tour/", 0}, {"/3ds/zeldatp/tour", "x.gci", 900000008},
    {"/3ds/zeldatp/EUR", "Card A/", 0}, {"/3ds/zeldatp/EUR/Card A", "01-GZ2P-gczelda2.gci", 600000000}, {"/3ds/zeldatp/EUR/Card A", "x.backup", 900000007},
    {"/3ds/MK64", "eeprom.bin", 600000001}, {"/3ds/MK64", "controller-pak.bin", 600000002}, {"/3ds/MK64", "mk64.o2r", 900000006},
    {"/3ds/mutiny", "data/", 0},
};
#define CARD (sizeof(s_card) / sizeof(*s_card))
static struct { char dir[200]; u32 at; } s_dirs[12];
static int s_open;
static bool s_broken;
static const char *plain(const void *p) { static char b[200]; u32 i = 0; do b[i] = (char)((const u16 *)p)[i]; while (b[i++]); return b; }
Result FSUSER_OpenDirectory(Handle *d, FS_Archive a, FS_Path p)
{
    (void)a;
    const char *want = plain(p.data);
    assert(p.size == 2 * (strlen(want) + 1));
    for (u32 i = 0; i < CARD; i++) if (!strcmp(s_card[i].dir, want)) { strcpy(s_dirs[s_open].dir, want); s_dirs[s_open].at = 0; *d = (Handle)s_open++; return 0; }
    return (Result)0xC8804471;
}
Result FSDIR_Read(Handle d, u32 *got, u32 n, FS_DirectoryEntry *e)
{
    assert(n == 1 && (int)d == s_open - 1);
    if (s_broken) return -1;
    for (u32 *i = &s_dirs[d].at; *i < CARD; ++*i) {
        if (strcmp(s_card[*i].dir, s_dirs[d].dir)) continue;
        const char *c = s_card[(*i)++].name;
        for (u32 k = 0; k < 100; k++) { e->name[k] = (u16)c[k]; if (!c[k]) { e->attributes = c[k - 1] == '/' ? FS_ATTRIBUTE_DIRECTORY : 0; if (e->attributes) e->name[k - 1] = 0; break; } }
        *got = 1;
        return 0;
    }
    *got = 0;
    return 0;
}
Result FSDIR_Close(Handle d) { assert((int)d == s_open - 1); s_open--; return 0; }

FS_Path fsMakePath(int type, const char *p) { return (FS_Path){type, 0, p}; }
Result FSUSER_GetSdmcCtrRootPath(u8 *out, u32 len) { (void)len; const char *r = "/Nintendo 3DS/ID0/ID1"; u16 *o = (u16 *)out; while ((*o++ = (u16)*r++)); return 0; }
Result FSUSER_OpenArchive(FS_Archive *a, int id, FS_Path p) { (void)p; assert(id == ARCHIVE_SDMC); *a = 1; return 0; }
Result FSUSER_CloseArchive(FS_Archive a) { (void)a; return 0; }
Result FSUSER_ControlArchive(FS_Archive a, int act, void *in, u32 n, void *out, u32 m) 
{
    (void)a; (void)act;
    const char *want = plain(in);
    char full[300];
    assert(n == 2 * (strlen(want) + 1) && m == 8);
    for (u32 i = 0; i < CARD; i++) { snprintf(full, sizeof(full), "%s/%s", s_card[i].dir, s_card[i].name); if (!strcmp(full, want)) { *(u64 *)out = s_card[i].when * 1000ULL; return 0; } }
    return -1;
}
Result FSUSER_OpenFile(Handle *f, FS_Archive a, FS_Path p, u32 flags, u32 attr)
{
    (void)a; (void)flags; (void)attr;
    for (u32 i = 0; i < p.size / 2; i++) s_asked[i] = (char)((const u16 *)p.data)[i];
    s_f = fopen(s_path, "rb");
    *f = 1;
    return s_f ? 0 : (Result)0xC8804478; // FS not found
}
Result FSFILE_GetSize(Handle f, u64 *size) { (void)f; fseek(s_f, 0, SEEK_END); *size = (u64)ftell(s_f); return 0; }
Result FSFILE_Read(Handle f, u32 *got, u64 off, void *b, u32 len) { (void)f; fseek(s_f, (long)off, SEEK_SET); *got = (u32)fread(b, 1, len, s_f); return 0; }
Result FSFILE_Close(Handle f) { (void)f; fclose(s_f); return 0; }
u64 osGetTime(void) { return (946684800ULL + 910000000 + 2208988800ULL) * 1000; }

static bool with(u32 size, int fill, long mark, int value)
{
    u8 *b = malloc(size);
    memset(b, fill, size);
    for (u32 i = 0; i < 32 && i < size; i++) b[i] = (u8)(i * 37 + 1);
    if (mark >= 0) b[mark] = (u8)value;
    FILE *f = fopen(s_path, "wb");
    fwrite(b, 1, size, f);
    fclose(f);
    free(b);
    return plSaveUnused(0x0004000000125600);
}

int main(int argc, char **argv)
{
    for (int i = 1; i < argc; i++) { s_path = argv[i]; printf("%s %s\n", plSaveUnused(1) ? "UNUSED" : "save  ", s_path); }
    if (argc > 1) return 0;
    char tmp[] = "/tmp/savesync-unused-XXXXXX";
    int fd = mkstemp(tmp);
    assert(fd >= 0);
    s_path = tmp;
    static const u32 sizes[] = {131072, 196608, 524288, 1048576, 52428800};
    for (u32 i = 0; i < 5; i++) {
        assert(with(sizes[i], 0xFF, -1, 0) && with(sizes[i], 0, -1, 0));
        assert(!with(sizes[i], 0x41, -1, 0));
        assert(!with(sizes[i], 0xFF, 32, 0) && !with(sizes[i], 0xFF, 0x100, 'D') && !with(sizes[i], 0, 0x1234, 1));
        assert(!with(sizes[i], 0xFF, (long)sizes[i] - 1, 0));
    }
    assert(strcmp(s_asked, "/Nintendo 3DS/ID0/ID1/title/00040000/00125600/data/00000001.sav") == 0);
    assert(!with(0, 0, -1, 0) && !with(40, 0xFF, -1, 0));
    remove(tmp);
    assert(plSaveUnused(1)); // there isn't even a file
    // Games that save in a folder of the SD card: only their save counts, not what is next to it.
    assert(plFolderFiles(0x000400000D051000) == 1 && plSaveTime(0x000400000D051000) == 946684800u + 600000000);
    assert(plFolderFiles(0x0004000005A27000) == 2 && plSaveTime(0x0004000005A27000) == 946684800u + 600000002);
    assert(plFolderFiles(0x000400000F4D1100) == 0 && plSaveTime(0x000400000F4D1100) == 0);
    assert(plFolderFiles(0x000400000D053000) == 0 && plSaveTime(0x000400000D053000) == 0); // there isn't even a folder
    s_broken = true; assert(plFolderFiles(0x000400000D051000) == -1 && s_open == 0);
    puts("unused: OK");
    return 0;
}
