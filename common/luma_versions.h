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

// A newer Luma whose sysmodules/pm folder is still this one, by its git hash, works with the last pm (common/luma.c).
// The ones found are written down for pm: up to LUMA_ALSO_MAX pairs of u32, which pm it is and with which Luma.
#define LUMA_NEWEST_PM   1305
#define LUMA_NEWEST_TREE "541c9d885262942652aa57da029421d836745927" // git rev-parse v13.5:sysmodules/pm
#define LUMA_ALSO_FILE   "/3ds/SaveSync/luma.ok"
#define LUMA_ALSO_MAX    16
#define LUMA_WEEK_FILE   "/3ds/SaveSync/luma.week" // when the module has to look for a new one again

// When Luma changes under a pm that isn't for it, pm moves itself here. The app sees it and puts the right one.
#define LUMA_PM_FILE "/luma/sysmodules/pm.cxi"
// All of them are also left here, so that pm can put the right one in place by itself: LUMA_PM_SPARE(1304).
#define LUMA_PM_SPARE(id) "/3ds/SaveSync/pm-" #id ".cxi"
// If it exists, Resume is installed in the HOME Menu, and pm opens it when it has had to step aside.
#define LUMA_OPEN_FILE    "/3ds/SaveSync/luma.open"
#define LUMA_PM_AWAY "/3ds/SaveSync/pm.off"
