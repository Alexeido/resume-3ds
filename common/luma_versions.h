// Which Luma versions autostart works with, and the pm.cxi for each. Shared by the app and by pm itself
// (luma-pm/resume.c), so it only has macros. To add a version, see docs/development.md.
#pragma once
#define LUMA_VERSION(major, minor, build) ((major) << 24 | (minor) << 16 | (build) << 8) // as svcGetSystemInfo(0x10000, 0) says it

// Number in its product code (SAVESYNC-PMnnnn), first and last Luma, file.
// From 13.0 to 13.4 Luma's pm is the same: compiled, not one byte changes.
#define LUMA_PMS(X) \
    X(1304, LUMA_VERSION(13, 0, 0), LUMA_VERSION(13, 4, 0), "romfs:/pm-13.4.cxi") \
    X(1305, LUMA_VERSION(13, 5, 0), LUMA_VERSION(13, 5, 0), "romfs:/pm-13.5.cxi")

#define LUMA_OLDEST      LUMA_VERSION(13, 0, 0)
#define LUMA_OLDEST_TEXT "13.0"
#define LUMA_NEWEST      LUMA_VERSION(13, 5, 0)
#define LUMA_NEWEST_TEXT "13.5"

// When Luma changes under a pm that isn't for it, pm moves itself here. The app sees it and puts the right one.
#define LUMA_PM_FILE "/luma/sysmodules/pm.cxi"
#define LUMA_PM_AWAY "/3ds/SaveSync/pm.off"
