// The check that pm does when the console boots (luma-pm/resume.c): which Luma it accepts, and what it leaves
// on the SD card when it isn't its own. Built once for each pm, with its RESUME_PM.
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
static unsigned char s_params[0x1000];
#define RESUME_PARAMS s_params
#include "../luma-pm/resume.c"

MockKernelConfig mockConfig = {6};
Manager g_manager;
static struct { bool pm, away, folder, readOnly, stuck, noKext, noFs, spare[2], open, noMap, noPxi; int notYet; } s_sd;
static char s_steps[8]; // of the reboot that opens Resume
static u32 s_running, s_also[4], s_alsoLen; // luma.ok
static int s_reboots, s_open, s_fs, s_touched;

Result svcGetSystemInfo(s64 *out, u32 type, s32 param)
{
    assert(param == 0);
    if (s_sd.noKext) return -1;
    if (type == 0x20000) return 1;
    assert(type == 0x10000);
    *out = s_running;
    return 0;
}
static void step(char c) { s_steps[strlen(s_steps)] = c; assert(strlen(s_steps) < 7); }
Result svcKernelSetState(u32 type, ...)
{
    va_list ap;
    va_start(ap, type);
    int what = type == 3 ? va_arg(ap, int) : 0;
    va_end(ap);
    assert(!s_open && !s_fs);
    if (type == 3 && what == 0) { if (s_sd.noMap) return -1; memset(s_params, 0xAA, sizeof(s_params)); step('m'); return 0; }
    if (type == 3) { assert(what == 1); step('c'); return 0; }
    assert(type == 7);
    s_reboots++;
    return 0;
}
static ProcessData s_pxi = {44, 4};
ProcessData *ProcessList_FindProcessById(const ProcessList *l, u32 pid) { assert(l == &g_manager.processList && pid == 4); return s_sd.noPxi ? NULL : &s_pxi; }
Result ProcessData_Notify(const ProcessData *p, u32 id) { assert(p == &s_pxi && id == 0x100); step('p'); return 0; }
Result svcWaitSynchronization(Handle h, s64 ns) { assert(h == 44 && ns > 0 && ns < 5000000000LL); step('w'); return 0; }
void svcSleepThread(s64 ns) { assert(ns > 0); }
Result fsInit(void) { s_touched++; if (s_sd.noFs) return -1; s_fs++; return 0; }
void fsExit(void) { s_fs--; }
Result FSUSER_OpenArchive(FS_Archive *a, int id, FS_Path p)
{
    assert(id == ARCHIVE_SDMC && p.type == PATH_EMPTY && s_fs);
    if (s_sd.notYet-- > 0) return -1;
    *a = 7; s_open++;
    return 0;
}
Result FSUSER_CloseArchive(FS_Archive a) { assert(a == 7); s_open--; return 0; }
static bool *file(FS_Archive a, FS_Path p)
{
    assert(a == 7 && s_open && p.type == PATH_ASCII);
    if (!strcmp(p.data, "/luma/sysmodules/pm.cxi")) return &s_sd.pm;
    if (!strcmp(p.data, "/3ds/SaveSync/pm-1304.cxi")) return &s_sd.spare[0];
    if (!strcmp(p.data, "/3ds/SaveSync/pm-1305.cxi")) return &s_sd.spare[1];
    if (!strcmp(p.data, "/3ds/SaveSync/luma.open")) return &s_sd.open;
    assert(!strcmp(p.data, "/3ds/SaveSync/pm.off")); // it touches nothing else
    return &s_sd.away;
}
Result FSUSER_DeleteFile(FS_Archive a, FS_Path p)
{
    bool *f = file(a, p);
    if (!*f || s_sd.readOnly) return -1;
    if (!s_sd.stuck) *f = false; // stuck: a card that says yes and writes nothing
    return 0;
}
Result FSUSER_RenameFile(FS_Archive a, FS_Path from, FS_Archive b, FS_Path to)
{
    bool *f = file(a, from), *t = file(b, to);
    if (!*f || *t || s_sd.readOnly || !s_sd.folder) return -1;
    if (!s_sd.stuck) { *f = false; *t = true; }
    return 0;
}
Result FSUSER_OpenFile(Handle *f, FS_Archive a, FS_Path p, u32 flags, u32 attr)
{
    (void)attr;
    assert(flags == FS_OPEN_READ);
    if (!strcmp(p.data, "/3ds/SaveSync/luma.ok")) { *f = 4; s_open++; return s_alsoLen ? 0 : (s_open--, -1); }
    *f = 3; s_open++;
    return *file(a, p) ? 0 : (s_open--, -1);
}
Result FSFILE_Read(Handle f, u32 *got, u64 off, void *b, u32 len)
{
    assert(f == 4 && off == 0 && len == LUMA_ALSO_MAX * 8);
    memcpy(b, s_also, *got = s_alsoLen);
    return 0;
}
Result FSFILE_Close(Handle f) { assert(f == 3 || f == 4); s_open--; return 0; }

static void boot(u32 luma) { s_running = luma; s_reboots = s_touched = 0; g_resumeAway = false; memset(s_steps, 0, sizeof(s_steps)); resumeCheckLuma(); assert(!s_open && !s_fs); }

int main(void)
{
    // Every 13.x there is, plus what is around them.
    static const struct { u32 v; int pm; } all[] = {
        {LUMA_VERSION(12, 0, 0), 0}, {LUMA_VERSION(12, 1, 3), 0}, {LUMA_VERSION(13, 0, 0), 1304}, {LUMA_VERSION(13, 0, 1), 1304},
        {LUMA_VERSION(13, 0, 2), 1304}, {LUMA_VERSION(13, 1, 0), 1304}, {LUMA_VERSION(13, 1, 1), 1304}, {LUMA_VERSION(13, 1, 2), 1304},
        {LUMA_VERSION(13, 2, 0), 1304}, {LUMA_VERSION(13, 2, 1), 1304}, {LUMA_VERSION(13, 3, 0), 1304}, {LUMA_VERSION(13, 3, 1), 1304},
        {LUMA_VERSION(13, 3, 2), 1304}, {LUMA_VERSION(13, 3, 3), 1304}, {LUMA_VERSION(13, 4, 0), 1304}, {LUMA_VERSION(13, 4, 1), 0},
        {LUMA_VERSION(13, 5, 0), 1305}, {LUMA_VERSION(13, 5, 1), 0}, {LUMA_VERSION(13, 6, 0), 0}, {LUMA_VERSION(14, 0, 0), 0}};
    int away = 0;
    for (u32 i = 0; i < sizeof(all) / sizeof(*all); i++) {
        bool mine = all[i].pm == RESUME_PM;
        memset(&s_sd, 0, sizeof(s_sd));
        s_sd.pm = s_sd.folder = true;
        s_sd.away = i & 1; // one from another time
        boot(all[i].v);
        if (mine) { assert(!s_reboots && !g_resumeAway && s_sd.pm && !s_touched); continue; } // not even a look at the card
        assert(s_reboots == 1 && !s_sd.pm && s_sd.away);
        away++;
        // If it were to run again without its file (Luma in the NAND), it doesn't reboot forever.
        boot(all[i].v);
        assert(!s_reboots && g_resumeAway);
    }
    const u32 other = LUMA_VERSION(14, 0, 0);
#define SD(...) memset(&s_sd, 0, sizeof(s_sd)), s_sd = (__typeof__(s_sd)){.pm = true, __VA_ARGS__}
    SD(.folder = false); boot(other); assert(s_reboots == 1 && !s_sd.pm && !s_sd.away);          // deleted instead
    SD(.folder = true, .notYet = 5); boot(other); assert(s_reboots == 1 && s_sd.away);           // the card takes a moment
    SD(.folder = true, .notYet = 99); boot(other); assert(!s_reboots && g_resumeAway && s_sd.pm);
    SD(.folder = true, .readOnly = true); boot(other); assert(!s_reboots && g_resumeAway);       // locked card
    SD(.folder = true, .stuck = true); boot(other); assert(!s_reboots && g_resumeAway);
    SD(.folder = true, .noFs = true); boot(other); assert(!s_reboots && g_resumeAway);
    SD(.folder = true, .noKext = true); boot(other); assert(!s_reboots && !g_resumeAway && s_sd.pm); // it can't know
    // A newer one that Resume has checked: only that one, with that pm, wherever it is in the list, and not if it is cut.
    const u32 next = LUMA_VERSION(13, 9, 0);
    const struct { u32 list[4], len; bool good; } also[] = {
        {{RESUME_PM, other}, 8, true}, {{RESUME_PM, next}, 8, false}, {{RESUME_PM + 1, other}, 8, false}, {{RESUME_PM, other}, 4, false},
        {{RESUME_PM, next, RESUME_PM, other}, 16, true}, {{RESUME_PM, other, RESUME_PM, next}, 16, true}, {{RESUME_PM, next, RESUME_PM, other}, 12, false},
        {{RESUME_PM + 1, other, RESUME_PM, next}, 16, false}};
    for (u32 i = 0; i < sizeof(also) / sizeof(*also); i++) {
        memcpy(s_also, also[i].list, sizeof(s_also)); s_alsoLen = also[i].len;
        SD(.folder = true, .open = true); boot(other);
        assert(!strcmp(s_steps, also[i].good ? "" : "mpwc"));
        assert(s_reboots == !also[i].good && s_sd.pm == also[i].good && g_resumeAway == !also[i].good);
    }
    // Going from one of ours to another, the right one takes its place, and there is nothing to say.
    const int him = RESUME_PM == 1304;                                         // the other one, in spare[]
    const u32 his = him ? LUMA_VERSION(13, 5, 0) : LUMA_VERSION(13, 2, 1);
    s_alsoLen = 0;
    SD(.folder = true, .open = true, .spare = {true, true}); boot(his);
    assert(s_reboots == 1 && s_sd.pm && s_sd.away && !s_sd.spare[him] && s_sd.spare[!him] && !s_steps[0]);
    boot(his); assert(s_reboots == 1 && !s_sd.pm && !strcmp(s_steps, "mpwc")); // it was the wrong one: only once
    boot(his); assert(!s_reboots);
    s_also[0] = him ? 1305 : 1304; s_also[1] = other; s_alsoLen = 8;           // and also with an approved one
    SD(.folder = true, .open = true, .spare = {true, true}); boot(other); assert(s_reboots == 1 && s_sd.pm && !s_sd.spare[him] && !s_steps[0]);
    s_alsoLen = 0;
    SD(.folder = true, .open = true, .spare = {true, true}); boot(other);      // none is good
    assert(s_reboots == 1 && !s_sd.pm && s_sd.spare[0] && s_sd.spare[1] && !strcmp(s_steps, "mpwc"));
    SD(.folder = true, .spare = {true, true}); boot(other); assert(s_reboots == 1 && !s_steps[0]); // Resume isn't in the HOME Menu
    SD(.folder = true, .open = true, .noMap = true); boot(other); assert(s_reboots == 1 && !s_steps[0]);
    SD(.folder = true, .open = true, .noPxi = true); boot(other); assert(s_reboots == 1 && !strcmp(s_steps, "mc"));
    // What is left for the next boot, as Luma's arm9 and the HOME Menu read it.
    u32 w[8];
    memcpy(w, s_params + 0x500, 24); assert(w[0] == 3 && w[1] == 0x98 && w[2] == 0x005A5D00 && w[3] == 0x00040000 && w[4] == 1 && w[5] == 0xFFFFFFFF);
    memcpy(w, s_params + 0x438, 8); memset(s_params + 0x43C, 0, 4);
    assert(w[0] == 0xFFFF && w[1] == crc32(s_params + 0x400, 0x140) && s_params[0x400] == 6 && s_params[0x440] == 0 && s_params[0] == 0);
    assert(crc32((const u8 *)"123456789", 9) == 0xCBF43926);
    assert(LUMA_NEWEST_PM == 1305 && strlen(LUMA_NEWEST_TREE) == 40);
    printf("pm %d: OK (steps aside in %d of %u versions of Luma)\n", RESUME_PM, away, (u32)(sizeof(all) / sizeof(*all)));
    return 0;
}
