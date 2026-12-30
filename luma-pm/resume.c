// Resume: added to Luma's pm when it is built (see the Makefile).
//
// This pm replaces the one inside Luma, and each one is only good for some versions. If Luma has been
// updated without turning autostart off, this is still the old one, and it might not get the console
// to the HOME Menu. So the first thing it does is look at which Luma is running: if it isn't one of
// its own, it moves itself out of the way and reboots, and Luma starts with the pm it brings.
#include <3ds.h>
#include "resume.h"
#include "resume_pm.h" // RESUME_PM: which of the ones in LUMA_PMS this is
#include "luma_versions.h"

bool g_resumeAway;
static u32 s_luma;

static bool isForThisLuma(void)
{
    s64 v = 0;
    // Luma's kernel extension answers 1. Without it there is no way to know: leave everything as it is.
    if (svcGetSystemInfo(&v, 0x20000, 0) != 1 || R_FAILED(svcGetSystemInfo(&v, 0x10000, 0)) || v == 0) return true;
    const u32 now = s_luma = (u32)v & ~0xFFu;
#define X(id, first, last, file) if (id == RESUME_PM && now >= (first) && now <= (last)) return true;
    LUMA_PMS(X)
#undef X
    return false;
}

// Resume found out that this newer Luma has the same pm as ours.
static bool isApproved(FS_Archive sd)
{
    Handle f;
    u32 is[LUMA_ALSO_MAX][2], got = 0;
    if (R_FAILED(FSUSER_OpenFile(&f, sd, fsMakePath(PATH_ASCII, LUMA_ALSO_FILE), FS_OPEN_READ, 0))) return false;
    Result res = FSFILE_Read(f, &got, 0, is, sizeof(is));
    FSFILE_Close(f);
    if (R_FAILED(res)) return false;
    for (u32 i = 0; i < got / sizeof(is[0]); i++) if (is[i][0] == RESUME_PM && is[i][1] == s_luma) return true;
    return false;
}

// True only if the file was there and no longer is: rebooting without that would never end.
static bool stepAside(FS_Archive sd)
{
    Handle f;
    FS_Path pm = fsMakePath(PATH_ASCII, LUMA_PM_FILE), away = fsMakePath(PATH_ASCII, LUMA_PM_AWAY);
    FSUSER_DeleteFile(sd, away); // renaming doesn't replace
    Result res = FSUSER_RenameFile(sd, pm, sd, away);
    if (R_FAILED(res)) res = FSUSER_DeleteFile(sd, pm); // without Resume's folder there is nowhere to leave it
    if (R_FAILED(res)) return false;
    if (R_FAILED(FSUSER_OpenFile(&f, sd, pm, FS_OPEN_READ, 0))) return true;
    FSFILE_Close(f);
    return false;
}

void resumeCheckLuma(void)
{
    FS_Archive sd;
    Result res = -1;
    bool reboot = false;
    if (isForThisLuma()) return;
    g_resumeAway = true; // if it can't step aside: carry on as well as possible, without starting anything of ours
    if (R_FAILED(fsInit())) return;
    for (u32 i = 0; i < 20 && R_FAILED(res); i++) { // it is early: the SD card may need a moment
        if (i > 0) svcSleepThread(100 * 1000 * 1000LL);
        res = FSUSER_OpenArchive(&sd, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""));
    }
    if (R_SUCCEEDED(res)) {
        if (isApproved(sd)) g_resumeAway = false;
        else reboot = stepAside(sd);
        FSUSER_CloseArchive(sd);
    }
    fsExit();
    if (reboot) svcKernelSetState(7); // and doesn't come back
}
