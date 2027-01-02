// Just enough libctru to test common/savetime_3ds.c and app/source/update.c on the PC.
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64; typedef int32_t s32;
typedef s32 Result; typedef u32 Handle; typedef u64 FS_Archive;
typedef struct { int type; u32 size; const void *data; } FS_Path;
enum { PATH_EMPTY, PATH_UTF16, ARCHIVE_SDMC, ARCHIVE_ACTION_GET_TIMESTAMP, FS_OPEN_READ, FS_ATTRIBUTE_DIRECTORY, RS_NOTFOUND = 4 };
typedef struct { u16 name[0x106]; u32 attributes; u64 fileSize; } FS_DirectoryEntry;
#define R_SUCCEEDED(r) ((r) >= 0)
#define R_FAILED(r) ((r) < 0)
#define R_SUMMARY(r) (((r) >> 21) & 0x3F)
FS_Path fsMakePath(int type, const char *p);
Result FSUSER_GetSdmcCtrRootPath(u8 *out, u32 len);
Result FSUSER_OpenArchive(FS_Archive *a, int id, FS_Path p);
Result FSUSER_CloseArchive(FS_Archive a);
Result FSUSER_ControlArchive(FS_Archive a, int act, void *in, u32 inLen, void *out, u32 outLen);
Result FSUSER_OpenFile(Handle *f, FS_Archive a, FS_Path p, u32 flags, u32 attr);
Result FSUSER_OpenDirectory(Handle *d, FS_Archive a, FS_Path p);
Result FSDIR_Read(Handle d, u32 *got, u32 n, FS_DirectoryEntry *e);
Result FSDIR_Close(Handle d);
Result FSFILE_GetSize(Handle f, u64 *size);
Result FSFILE_Read(Handle f, u32 *got, u64 off, void *b, u32 len);
Result FSFILE_Close(Handle f);
u64 osGetTime(void);
enum { MEDIATYPE_SD = 1, FS_WRITE_FLUSH = 1 };
bool envIsHomebrew(void);
Result AM_StartCiaInstall(int media, Handle *cia);
Result AM_FinishCiaInstall(Handle cia);
Result AM_CancelCIAInstall(Handle cia);
Result FSFILE_Write(Handle f, u32 *put, u64 off, const void *b, u32 len, u32 flags);
