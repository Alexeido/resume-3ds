// Just enough libctru to test luma-pm/resume.c on the PC.
#pragma once
#include <3ds/types.h>
typedef s32 Result; typedef u32 Handle; typedef u64 FS_Archive;
typedef struct { int type; const char *data; } FS_Path;
enum { PATH_EMPTY, PATH_ASCII, ARCHIVE_SDMC, FS_OPEN_READ };
#define R_SUCCEEDED(r) ((r) >= 0)
#define R_FAILED(r) ((r) < 0)
static inline FS_Path fsMakePath(int type, const char *p) { return (FS_Path){type, p}; }
Result svcGetSystemInfo(s64 *out, u32 type, s32 param);
Result svcKernelSetState(u32 type, ...);
Result svcWaitSynchronization(Handle h, s64 ns);
typedef struct { u8 app_memtype; } MockKernelConfig;
extern MockKernelConfig mockConfig;
#define OS_KernelConfig (&mockConfig)
void svcSleepThread(s64 ns);
Result fsInit(void);
void fsExit(void);
Result FSUSER_OpenArchive(FS_Archive *a, int id, FS_Path p);
Result FSUSER_CloseArchive(FS_Archive a);
Result FSUSER_DeleteFile(FS_Archive a, FS_Path p);
Result FSUSER_RenameFile(FS_Archive a, FS_Path from, FS_Archive b, FS_Path to);
Result FSUSER_OpenFile(Handle *f, FS_Archive a, FS_Path p, u32 flags, u32 attr);
Result FSFILE_Read(Handle f, u32 *got, u64 off, void *b, u32 len);
Result FSFILE_Close(Handle f);
