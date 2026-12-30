// What can be known about a save from its file on the SD card, without opening it.
#include <3ds.h>
#include <string.h>
#include "plat.h"

#define UNIX_2000 946684800u
#define MS_1900_1970 2208988800000ULL

uint32_t plNow(void) { return (u32)((osGetTime() - MS_1900_1970) / 1000); }

// Path of a save's file on the SD card. NULL if the console's folder is unknown.
static u16 s_file[0x140];

static bool openSd(uint64_t tid, FS_Archive *sd, FS_Path *file)
{
    static const char hex[] = "0123456789abcdef", mid[] = "/title/00040000/", tail[] = "/data/00000001.sav";
    static u32 root; // length of "/Nintendo 3DS/<id0>/<id1>"
    if (!root) {
        if (R_FAILED(FSUSER_GetSdmcCtrRootPath((u8 *)s_file, 0x100))) return false;
        while (root < 0xF0 && s_file[root]) root++;
        if (root < 10 || root == 0xF0) { root = 0; return false; }
    }
    u16 *o = s_file + root;
    for (const char *c = mid; *c; c++) *o++ = (u16)*c;
    for (int i = 28; i >= 0; i -= 4) *o++ = (u16)hex[(u32)tid >> i & 15];
    for (const char *c = tail; *c; c++) *o++ = (u16)*c;
    *o++ = 0;
    *file = (FS_Path){PATH_UTF16, (u32)((u8 *)o - (u8 *)s_file), s_file};
    return R_SUCCEEDED(FSUSER_OpenArchive(sd, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, "")));
}

uint32_t plSaveTime(uint64_t tid)
{
    FS_Archive sd;
    FS_Path file;
    u64 ms = 0;
    if (!openSd(tid, &sd, &file)) return 0;
    Result res = FSUSER_ControlArchive(sd, ARCHIVE_ACTION_GET_TIMESTAMP, (void *)file.data, file.size, &ms, sizeof(ms));
    FSUSER_CloseArchive(sd);
    // An impossible date (saved before moving the clock back, SD card without dates) is worse than
    // none. Before 2011 it is only believed if the clock is also set back there.
    u32 t = (u32)(ms / 1000) + UNIX_2000, now = plNow();
    return R_SUCCEEDED(res) && ms && (t > 1300000000u || now < 1300000000u) && t <= now + 86400 ? t : 0;
}

// Changes every time the game saves: the beginning of the file carries a signature of everything
// else. It is a tiny read, much shorter than opening the save. 0: it can't be read.
uint32_t plSaveMark(uint64_t tid)
{
    static u8 b[512];
    FS_Archive sd;
    FS_Path file;
    Handle f;
    u32 got = 0, h = 2166136261u;
    if (!openSd(tid, &sd, &file)) return 0;
    if (R_SUCCEEDED(FSUSER_OpenFile(&f, sd, file, FS_OPEN_READ, 0))) {
        if (R_FAILED(FSFILE_Read(f, &got, 0, b, sizeof(b)))) got = 0;
        FSFILE_Close(f);
    }
    FSUSER_CloseArchive(sd);
    for (u32 i = 0; i < got; i++) h = (h ^ b[i]) * 16777619u;
    return got == sizeof(b) ? h | 1 : 0;
}

// When a game is installed, the console reserves its save file: a 32-byte header and the
// rest filled with one value (FF or 00). A real save is encrypted and never looks like that.
bool plSaveUnused(uint64_t tid)
{
    static u8 b[4096];
    FS_Archive sd;
    FS_Path file;
    Handle f;
    u64 size = 0;
    if (!openSd(tid, &sd, &file)) return false;
    Result res = FSUSER_OpenFile(&f, sd, file, FS_OPEN_READ, 0);
    if (R_FAILED(res)) {
        FSUSER_CloseArchive(sd);
        return R_SUMMARY(res) == RS_NOTFOUND; // not even a slot: nothing to lose either
    }
    bool same = R_SUCCEEDED(FSFILE_GetSize(f, &size)) && size > 64;
    int fill = -1;
    // The first 64 KB in full, then a sample every 64 KB, and the end.
    for (u64 off = 0; same && off < size; off += off < 0x10000 ? sizeof(b) : 0x10000) {
        for (int end = 0; same && end < (off == 0 ? 2 : 1); end++) {
            u64 at = end && size > sizeof(b) ? size - sizeof(b) : off;
            u32 got = 0, i = at < 32 ? 32 - (u32)at : 0;
            same = R_SUCCEEDED(FSFILE_Read(f, &got, at, b, sizeof(b))) && got > i;
            if (same && fill < 0) { fill = b[i]; same = fill == 0 || fill == 0xFF; }
            for (; same && i < got; i++) same = b[i] == fill;
        }
    }
    FSFILE_Close(f);
    FSUSER_CloseArchive(sd);
    return same;
}
