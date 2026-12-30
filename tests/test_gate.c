// Who may touch each save and when, with a simulated clock and pm.
#define main sysmodule_main
#include "../sysmodule/source/main.c"
#undef main
#include <assert.h>

u64 mockTick = 1000 * SEC;
u32 mockCmd[64];
char *fake_heap_start, *fake_heap_end;
static u64 s_app; // open game according to pm (0: none)
static u32 s_pid = 1;
static u8 s_media = MEDIATYPE_SD;
static void (*s_during)(void);
static uint32_t s_date;

Result svcSendSyncRequest(Handle h)
{
    (void)h;
    u32 id = mockCmd[0] >> 16;
    FS_ProgramInfo i = {.programId = s_app, .mediaType = s_media};
    assert(id == 0x100);
    mockCmd[0] = IPC_MakeHeader(id, 7, 0);
    mockCmd[1] = s_app ? 0 : 0x80000000u | RS_NOTFOUND << 21;
    memcpy(mockCmd + 2, &i, sizeof(i));
    mockCmd[6] = s_pid;
    return 0;
}
static SsResult s_result = SS_OK;
SsResult ssSync(uint64_t only, bool *pending) { (void)only; *pending = false; if (s_during) s_during(); return s_result; }
SsResult ssLive(uint64_t tid, SsLive *what) { (void)tid; *what = LIVE_SAME; if (s_during) s_during(); return s_result; }
uint32_t plSaveTime(uint64_t tid) { (void)tid; return s_date; }
int plBattery(void) { return 5; }
u32 g_readMs;
void newsPost(bool show) { (void)show; }
const char *ssResultText(SsResult r) { (void)r; return ""; }
bool ssConfigParse(SsConfig *c, const char *t, size_t n) { (void)c; (void)t; (void)n; return true; }
Result srvInit(void) { return 0; } void srvExit(void) {} Result fsInit(void) { return 0; } void fsExit(void) {} void svcExitProcess(void) {}
Result svcSignalEvent(Handle h) { (void)h; return 0; } Result svcCreateEvent(Handle *h, int t) { (void)h; (void)t; return 0; }
void svcSleepThread(s64 n) { (void)n; } Result svcWaitSynchronization(Handle h, s64 n) { (void)h; (void)n; return 0; }
Result svcCloseHandle(Handle h) { (void)h; return 0; } Result svcGetSystemInfo(s64 *o, u32 a, s32 b) { (void)a; (void)b; *o = 0; return 0; }
Result svcReplyAndReceive(s32 *i, const Handle *h, s32 n, Handle r) { (void)i; (void)h; (void)n; (void)r; return -1; }
Result svcAcceptSession(Handle *s, Handle p) { (void)s; (void)p; return -1; }
Result svcCreatePort(Handle *s, Handle *c, const char *n, s32 m) { (void)s; (void)c; (void)n; (void)m; return -1; }
Result srvGetServiceHandle(Handle *h, const char *n) { (void)n; *h = 1; return 0; } void srvSetBlockingPolicy(bool b) { (void)b; }
Result srvSubscribe(u32 i) { (void)i; return 0; } Result srvReceiveNotification(u32 *i) { (void)i; return -1; } Result srvEnableNotification(Handle *h) { (void)h; return 0; }
u64 osGetTime(void) { return 0; } u32 osGetMemRegionFree(int r) { (void)r; return 0; }
Thread threadCreate(void (*f)(void *), void *a, size_t s, int p, int c, bool d) { (void)f; (void)a; (void)s; (void)p; (void)c; (void)d; return 0; }
Result threadJoin(Thread t, u64 n) { (void)t; (void)n; return 0; } FS_Path fsMakePath(int t, const void *p) { return (FS_Path){t, 0, p}; }
// The SD card: only games.txt exists.
Result FSUSER_OpenFile(Handle *h, FS_Archive a, FS_Path p, u32 f, u32 at) { (void)a; (void)at; *h = 7; return f == FS_OPEN_READ && !strcmp(p.data, SS_GAMES_FILE) ? 0 : -1; }
Result FSFILE_Read(Handle h, u32 *g, u64 o, void *b, u32 n) { (void)h; (void)o; (void)n; memcpy(b, "0004000000010100\n0004000000010200\n", 34); *g = 34; return 0; }
Result FSFILE_Close(Handle h) { (void)h; return 0; } Result FSFILE_Write(Handle h, u32 *g, u64 o, const void *b, u32 n, u32 f) { (void)h; (void)g; (void)o; (void)b; (void)n; (void)f; return 0; }
Result FSFILE_GetSize(Handle h, u64 *n) { (void)h; *n = 0; return 0; } Result FSUSER_DeleteFile(FS_Archive a, FS_Path p) { (void)a; (void)p; return 0; }
Result FSUSER_RenameFile(FS_Archive a, FS_Path p, FS_Archive b, FS_Path q) { (void)a; (void)p; (void)b; (void)q; return 0; }
Result FSUSER_CreateDirectory(FS_Archive a, FS_Path p, u32 x) { (void)a; (void)p; (void)x; return 0; } Result FSUSER_OpenArchive(FS_Archive *a, int i, FS_Path p) { (void)a; (void)i; (void)p; return 0; }
Result FSUSER_CloseArchive(FS_Archive a) { (void)a; return 0; }

#define A 0x0004000000010100ULL
#define B 0x0004000000010200ULL
#define X 0x0004000000099900ULL // not selected

static u32 ask(u64 tid)
{
    bool app = false;
    mockCmd[0] = IPC_MakeHeader(SS_CMD_PRELAUNCH, 2, 0);
    mockCmd[1] = (u32)tid; mockCmd[2] = (u32)(tid >> 32);
    handleCommand(&app);
    assert(mockCmd[1] == 0);
    return mockCmd[2];
}
// pm asks again every 100 ms; returns the last answer.
static u32 askFor(u64 tid, u32 secs)
{
    u32 r = 1;
    for (u32 i = 0; i < secs * 10 && r; i++) { mockTick += SEC / 10; r = ask(tid); }
    return r;
}
static void appear(u64 tid) { s_app = tid; s_pid++; refreshRunning("t"); }
static void run(void) { g_pre.state = PRE_RUNNING; doSync(OP_PRE, g_pre.tid); if (g_pre.state == PRE_RUNNING) g_pre.state = PRE_DONE; }

static void normalPre(void)
{
    assert(gateCanWrite() && !gateCancelled());
    assert(gateTake(A, true));
    assert(ask(A) == 1);
    // the write takes longer than the deadline:
    assert(askFor(A, 30) == 1);     // the game keeps waiting
    gateDrop();
    assert(gateCancelled());        // and nothing else gets started
    assert(!gateTake(A, true) && !gateTake(A, false));
}
static void slowPre(void)
{
    assert(askFor(A, 4) == 1);
    assert(askFor(A, 2) == 0);      // the network doesn't answer: the game starts anyway
    assert(gateCancelled() && !gateTake(A, true) && !gateTake(A, false));
}
static void alivePre(void)
{
    assert(askFor(A, 4) == 1);
    gateServerAlive();              // it answers: it gets more time to download the save
    assert(askFor(A, 10) == 1 && !gateCancelled());
    assert(askFor(A, 2) == 0 && gateCancelled());
}
static void idleAsked(void)
{
    assert(gateTake(B, true));
    assert(!gateCancelled());
    assert(ask(A) == 1);            // another game is requested: drop what was being done
    assert(gateCancelled());
    gateDrop();
}
static void idleNoWrite(void) { assert(!gateCanWrite() && !gateTake(A, true)); assert(gateTake(A, false)); gateDrop(); }
static void idleQuiet(void) { assert(!gateCanWrite() && !gateTake(A, false)); }

static int s_lives;
static void whileOpen(void)
{
    s_lives++;
    assert(!gateCanWrite() && !gateTake(A, true) && !gateTake(B, true) && !gateTake(B, false)); // only the open one, only to read
    assert(gateTake(A, false)); gateDrop(); assert(!gateCancelled());
}
static void whileOpenAsked(void)
{
    s_lives++;
    assert(gateTake(A, false)); assert(ask(A) == 1);  // reopened while it was being read: it waits
    assert(gateCancelled()); gateDrop();
}
static int lives(u32 secs) { s_lives = 0; for (u32 i = 0; i < secs; i += 2) { mockTick += 2 * SEC; live(); } return s_lives; }

int main(void)
{
    g_hook = true;
    reloadList();

    assert(ask(X) == 0);                                  // not selected: no waiting
    appear(X); assert(g_run.active);
    s_app = 0; refreshRunning("t"); assert(!g_run.active);

    assert(ask(A) == 1);                                  // selected: waits until it is up to date
    g_pre.state = PRE_RUNNING; doSync(OP_PRE, A); g_pre.state = PRE_DONE;
    assert(ask(A) == 0);
    assert(!gateTake(A, false) && !gateTake(A, true));    // allowed to open: untouchable
    assert(gateTake(B, false)); gateDrop();
    appear(A); assert(!gateTake(A, false));               // open: untouchable
    assert(gateTake(B, true)); gateDrop();
    s_app = 0; g_nextSync = mockTick + IDLE_SYNC; refreshRunning("t");
    assert(g_nextSync <= mockTick + 2 * SEC);             // on close it syncs right away
    assert(gateTake(A, false)); gateDrop();

    assert(ask(A) == 1); s_during = normalPre; run(); assert(ask(A) == 0); appear(A); s_app = 0; refreshRunning("t");
    mockTick += 100 * SEC;
    assert(ask(A) == 1); s_during = slowPre; run();
    mockTick += LAUNCH_WINDOW + SEC;                      // it never opened: touchable again
    s_during = NULL; assert(gateTake(A, false)); gateDrop();
    assert(ask(A) == 1); s_during = alivePre; run(); s_during = NULL;
    mockTick += LAUNCH_WINDOW + SEC;

    s_result = SS_ERR_NET; doSync(OP_IDLE, 0); s_result = SS_OK; // server down just now:
    assert(ask(A) == 0);                                  // don't even try, the game opens instantly
    mockTick += DOWN_MEMORY + SEC; assert(ask(A) == 1); g_pre.state = PRE_NONE;

    u32 e = gateEpoch();                                  // which saves may have changed
    doSync(OP_IDLE, 0); assert(gateEpoch() == e);
    appear(X); assert(gateEpoch() != e); e = gateEpoch();
    s_app = 0; refreshRunning("t"); assert(gateEpoch() != e); e = gateEpoch();
    doSync(OP_APP, 0); assert(gateEpoch() != e);
    mockTick += LAUNCH_WINDOW + SEC;

    s_during = idleAsked; doSync(OP_IDLE, 0); g_pre.state = PRE_NONE;
    g_hook = false; s_during = idleNoWrite; doSync(OP_IDLE, 0);  // without the modified pm, read only
    bool app = false;
    mockCmd[0] = IPC_MakeHeader(SS_CMD_APPSYNC, 0, 0); handleCommand(&app);
    assert(app && g_appSessions == 1 && g_appAsked && gateCanWrite()); // with the app in the foreground, yes
    g_appSessions = 0; g_appAsked = false;
    g_hook = true; g_quietUntil = mockTick + SEC; s_during = idleQuiet; doSync(OP_IDLE, 0); // just booted

    // The save of the open game: as soon as its date changes, and now and then just in case.
    g_quietUntil = 0; mockTick += 100 * SEC; s_during = whileOpen; g_paired = true;
    s_app = 0; refreshRunning("t"); assert(lives(120) == 0);
    appear(X); assert(lives(120) == 0);
    s_app = 0; refreshRunning("t"); appear(A); assert(lives(26) == 0 && lives(6) == 1 && lives(40) == 0);
    s_date = 5; assert(lives(4) == 0 && lives(2) == 1 && lives(50) == 0);
    s_result = SS_ERR_NET; s_date = 6; assert(lives(6) == 1 && lives(26) == 0 && lives(6) == 1); s_result = SS_OK;
    s_during = whileOpenAsked; assert(lives(60) >= 1); g_pre.state = PRE_NONE; g_launchTid = 0;
    assert(!gateTake(A, false) && !gateTake(A, true));    // outside of that, still untouchable
    s_app = 0; refreshRunning("t");

    s_during = NULL; s_media = MEDIATYPE_GAME_CARD; appear(A); // the cartridge neither blocks nor syncs
    assert(g_run.active && g_run.tid == 0);
    puts("gate: OK");
    return 0;
}
