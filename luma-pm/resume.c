// Resume: added to Luma's pm when it is built (see the Makefile).
//
// This pm replaces the one inside Luma, and each one is only good for some versions. If Luma has been
// updated without turning autostart off, this is still the old one, and it might not get the console
// to the HOME Menu. So the first thing it does is look at which Luma is running. If it isn't one of its
// own, it moves itself out of the way, leaves the right one in its place if there is one, and reboots.
// If there isn't, Luma starts with the pm it brings, and Resume opens by itself to say so: with that pm
// nothing of ours runs, so nobody else could.
#include <3ds.h>
#include <string.h>
#include "manager.h"
#include "resume.h"
#include "resume_pm.h" // RESUME_PM: which of the ones in LUMA_PMS this is
#include "luma_versions.h"

bool g_resumeAway;
static u32 s_luma;

// Which of our pms is good for the Luma that is running; 0: none.
static u32 pmInTable(void)
{
    s64 v = 0;
    // Luma's kernel extension answers 1. Without it there is no way to know: leave everything as it is.
    if (svcGetSystemInfo(&v, 0x20000, 0) != 1 || R_FAILED(svcGetSystemInfo(&v, 0x10000, 0)) || v == 0) return RESUME_PM;
    s_luma = (u32)v & ~0xFFu;
#define X(id, first, last, file) if (s_luma >= (first) && s_luma <= (last)) return id;
    LUMA_PMS(X)
#undef X
    return 0;
}

// The same, for a newer Luma that Resume found to have the same pm as one of ours.
static u32 pmApproved(FS_Archive sd)
{
    Handle f;
    u32 is[LUMA_ALSO_MAX][2], got = 0;
    if (R_FAILED(FSUSER_OpenFile(&f, sd, fsMakePath(PATH_ASCII, LUMA_ALSO_FILE), FS_OPEN_READ, 0))) return 0;
    Result res = FSFILE_Read(f, &got, 0, is, sizeof(is));
    FSFILE_Close(f);
    if (R_FAILED(res)) return 0;
    for (u32 i = 0; i < got / sizeof(is[0]); i++) if (is[i][1] == s_luma) return is[i][0];
    return 0;
}

static bool exists(FS_Archive sd, const char *path)
{
    Handle f;
    if (R_FAILED(FSUSER_OpenFile(&f, sd, fsMakePath(PATH_ASCII, path), FS_OPEN_READ, 0))) return false;
    FSFILE_Close(f);
    return true;
}

// True only if the file was there and no longer is: rebooting without that would never end.
static bool stepAside(FS_Archive sd)
{
    FS_Path pm = fsMakePath(PATH_ASCII, LUMA_PM_FILE), away = fsMakePath(PATH_ASCII, LUMA_PM_AWAY);
    FSUSER_DeleteFile(sd, away); // renaming doesn't replace
    Result res = FSUSER_RenameFile(sd, pm, sd, away);
    if (R_FAILED(res)) res = FSUSER_DeleteFile(sd, pm); // without Resume's folder there is nowhere to leave it
    return R_SUCCEEDED(res) && !exists(sd, LUMA_PM_FILE);
}

// It is moved, not copied: if it turned out to be the wrong one, it could only happen once.
static bool putRight(FS_Archive sd, u32 id)
{
    const char *spare = NULL;
#define X(n, first, last, file) if (id == n) spare = LUMA_PM_SPARE(n);
    LUMA_PMS(X)
#undef X
    return spare && R_SUCCEEDED(FSUSER_RenameFile(sd, fsMakePath(PATH_ASCII, spare), sd, fsMakePath(PATH_ASCII, LUMA_PM_FILE)));
}

// ---- Opening Resume in the next boot ----
//
// The HOME Menu opens a title when it starts if the parameters that one boot leaves to the next one say so. It is what
// Luma does for its "Hbmenu autoboot" (configureHomebrewAutobootCtr in arm9/source/deliver_arg.c), and the reboot is
// the one of ptm (PTMSYSM:LaunchFIRMRebootSystem). If any of this didn't work, the console would just boot as usual.

#ifndef RESUME_PARAMS
#define RESUME_PARAMS ((u8 *)0x12000000) // where pm maps them later on
#endif
#define APP_TID 0x00040000005A5D00ULL

static u32 crc32(const u8 *p, u32 n)
{
    u32 r = 0xFFFFFFFF;
    while (n--) {
        r ^= *p++;
        for (int i = 0; i < 8; i++) r = r >> 1 ^ (r & 1 ? 0xEDB88320 : 0);
    }
    return ~r;
}

static void openResumeNext(void)
{
    u8 *p = RESUME_PARAMS;
    const struct { u32 kind, source; u64 tid; u32 media; s32 parental3d; } open = {3, 0x98, APP_TID, 1 /* SD */, -1};
    if (R_FAILED(svcKernelSetState(3, 0, (u64)(uintptr_t)p))) return;
    memset(p, 0, 0x1000);
    p[0x400] = OS_KernelConfig->app_memtype;
    memcpy(p + 0x500, &open, sizeof(open));
    u32 check[2] = {0xFFFF, 0};
    memcpy(p + 0x438, check, sizeof(check));
    check[1] = crc32(p + 0x400, 0x140);
    memcpy(p + 0x438, check, sizeof(check));

    // On closing, the PXI module tells the ARM9 that this is a reboot. Otherwise it would look like the console was
    // just turned on, and the parameters would be ignored. Nothing can use the SD card from here on.
    ProcessData *pxi = ProcessList_FindProcessById(&g_manager.processList, 4);
    if (pxi != NULL && R_SUCCEEDED(ProcessData_Notify(pxi, 0x100))) svcWaitSynchronization(pxi->handle, 1500 * 1000 * 1000LL);
    svcKernelSetState(3, 1, 0ULL); // to where the next boot looks for them
}

void resumeCheckLuma(void)
{
    FS_Archive sd;
    Result res = -1;
    bool reboot = false, open = false;
    u32 right = pmInTable();
    if (right == RESUME_PM) return;
    g_resumeAway = true; // if it can't step aside: carry on as well as possible, without starting anything of ours
    if (R_FAILED(fsInit())) return;
    for (u32 i = 0; i < 20 && R_FAILED(res); i++) { // it is early: the SD card may need a moment
        if (i > 0) svcSleepThread(100 * 1000 * 1000LL);
        res = FSUSER_OpenArchive(&sd, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""));
    }
    if (R_SUCCEEDED(res)) {
        if (right == 0) right = pmApproved(sd);
        if (right == RESUME_PM) g_resumeAway = false;
        else if (stepAside(sd)) {
            reboot = true;
            open = !putRight(sd, right) && exists(sd, LUMA_OPEN_FILE);
        }
        FSUSER_CloseArchive(sd);
    }
    fsExit();
    if (open) openResumeNext();
    if (reboot) svcKernelSetState(7); // and doesn't come back
}
