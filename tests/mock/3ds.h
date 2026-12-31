// Just enough libctru to compile sysmodule/source/main.c on the PC (tests/test_gate.c).
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int32_t s32; typedef int64_t s64; typedef s32 Result; typedef u32 Handle; typedef u64 FS_Archive;
typedef int LightLock; typedef void *Thread;
typedef struct { int type; u32 size; const void *data; } FS_Path;
typedef struct { u64 programId; u8 mediaType; u8 pad[7]; } FS_ProgramInfo;
enum { MEDIATYPE_NAND, MEDIATYPE_SD, MEDIATYPE_GAME_CARD };
enum { PATH_EMPTY, PATH_ASCII };
enum { ARCHIVE_SDMC = 9, FS_OPEN_READ = 1, FS_OPEN_WRITE = 2, FS_OPEN_CREATE = 4, FS_WRITE_FLUSH = 1 };
static inline u32 IPC_Desc_CurProcessId(void) { return 0x20; }
enum { RESET_ONESHOT, MEMREGION_SYSTEM, MEMREGION_BASE, RS_NOTFOUND = 4 };
#define SYSCLOCK_ARM11 268111856
#define R_FAILED(r) ((r) < 0)
#define R_SUCCEEDED(r) ((r) >= 0)
#define R_SUMMARY(r) (((r) >> 21) & 0x3F)
#define IPC_MakeHeader(a, b, c) ((u32)(a) << 16 | (b) << 6 | (c))
#define sniprintf snprintf
#define vsniprintf vsnprintf
extern u64 mockTick; extern u32 mockCmd[64]; extern int mockLocked;
static inline u64 svcGetSystemTick(void) { return mockTick; }
static inline u32 *getThreadCommandBuffer(void) { return mockCmd; }
static inline void LightLock_Init(LightLock *l) { *l = 0; }
static inline void LightLock_Lock(LightLock *l) { if (*l) __builtin_trap(); *l = 1; } // twice = deadlock
static inline void LightLock_Unlock(LightLock *l) { if (!*l) __builtin_trap(); *l = 0; }
Result srvInit(void); void srvExit(void); Result fsInit(void); void fsExit(void); void svcExitProcess(void);
Result srvUnsubscribe(u32 id); Result svcCreateTimer(Handle *h, int t); Result svcSetTimer(Handle h, s64 first, s64 every);
Result svcSignalEvent(Handle h); Result svcCreateEvent(Handle *h, int t); void svcSleepThread(s64 ns);
Result svcWaitSynchronization(Handle h, s64 ns); Result svcCloseHandle(Handle h); Result svcSendSyncRequest(Handle h);
Result svcGetSystemInfo(s64 *o, u32 a, s32 b); Result svcReplyAndReceive(s32 *i, const Handle *h, s32 n, Handle r);
Result svcAcceptSession(Handle *s, Handle p); Result svcCreatePort(Handle *s, Handle *c, const char *n, s32 m);
Result srvGetServiceHandle(Handle *h, const char *n); void srvSetBlockingPolicy(bool b); Result srvSubscribe(u32 id);
Result srvReceiveNotification(u32 *id); Result srvEnableNotification(Handle *h); u64 osGetTime(void); u8 osGetWifiStrength(void); u32 osGetMemRegionFree(int r);
Thread threadCreate(void (*f)(void *), void *a, size_t s, int p, int c, bool d); Result threadJoin(Thread t, u64 ns);
FS_Path fsMakePath(int t, const void *p);
Result FSUSER_OpenFile(Handle *h, FS_Archive a, FS_Path p, u32 f, u32 at); Result FSFILE_Close(Handle h);
Result FSFILE_Read(Handle h, u32 *g, u64 o, void *b, u32 n); Result FSFILE_Write(Handle h, u32 *g, u64 o, const void *b, u32 n, u32 f);
Result FSFILE_GetSize(Handle h, u64 *n); Result FSUSER_DeleteFile(FS_Archive a, FS_Path p);
Result FSUSER_RenameFile(FS_Archive a, FS_Path p, FS_Archive b, FS_Path q); Result FSUSER_CreateDirectory(FS_Archive a, FS_Path p, u32 x);
Result FSUSER_OpenArchive(FS_Archive *a, int id, FS_Path p); Result FSUSER_CloseArchive(FS_Archive a);
