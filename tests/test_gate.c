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

Result svcSendSyncRequest(Handle h)
{
    (void)h;
    u32 id = mockCmd[0] >> 16;
    FS_ProgramInfo i = {.programId = s_app, .mediaType = s_media};
    if (id == SS_PM_QUERY) { mockCmd[1] = 0; mockCmd[2] = id; return 0; }
    assert(id == 0x100);
    mockCmd[0] = IPC_MakeHeader(id, 7, 0);
    mockCmd[1] = s_app ? 0 : 0x80000000u | RS_NOTFOUND << 21;
    memcpy(mockCmd + 2, &i, sizeof(i));
    mockCmd[6] = s_pid;
    return 0;
}
static SsResult s_result = SS_OK;
static int s_syncs;
static bool s_pend;
static bool s_paused;
SsResult ssSync(uint64_t only, bool *pending) { (void)only; s_syncs++; s_paused = false; *pending = s_pend; if (s_during) s_during(); return s_result; }
static SsLive s_what = LIVE_SAME;
SsResult ssLive(uint64_t tid, bool paused, SsLive *what) { (void)tid; s_paused = paused; *what = s_what; if (s_during) s_during(); return s_result; }
static u32 s_rate, s_left;
volatile SsProgress g_ssNow; volatile uint32_t g_ssMoved;
u32 ssRate(void) { return s_rate; } u32 ssSendLeft(void) { return s_left; }
static u32 s_mark, s_battery = 5, s_answers, s_timers;
static bool s_mute;
u32 plSaveMark(u64 tid) { (void)tid; return s_mark; }
u32 plNow(void) { return (u32)(mockTick / SEC); }
int plBattery(void) { return (int)s_battery; }
static int s_holds, s_held;
static int s_late;
void plNetHold(void) { s_holds++; s_held++; } void plNetLetGo(void) { s_holds--; } const char *netFailed(void) { return ""; }
static bool s_open; static int s_looks; // the lid; and it opens at this look
bool plLidOpen(void) { return s_open || (s_looks && !--s_looks); }
static int s_stays; static bool s_twice; static void askedAgain(void); // it has been told not to sleep; and it is asked again right then
bool plSleepReply(bool stay) { assert(stay || s_holds == 0 || s_late == SLEEP_MAX_MS / 1000); s_answers += !s_mute; s_stays += !s_mute && stay; if (s_twice) { s_twice = false; askedAgain(); } return !s_mute; }
Result svcCreateTimer(Handle *h, int t) { (void)t; *h = 3; return 0; }
Result svcSetTimer(Handle h, s64 first, s64 every) { (void)h; assert(first > 0 && every == 0); s_timers++; return 0; }
void newsPost(bool show) { (void)show; }
static int s_hellos;
void newsHello(void) { s_hellos++; }
static int s_watches;
void lumaWatch(void) { s_watches++; }
const char *ssResultText(SsResult r) { (void)r; return ""; }
bool ssConfigParse(SsConfig *c, const char *t, size_t n) { (void)c; (void)t; (void)n; return true; }
Result srvInit(void) { return 0; } void srvExit(void) {} Result fsInit(void) { return 0; } void fsExit(void) {} void svcExitProcess(void) {}
Result svcSignalEvent(Handle h) { (void)h; return 0; } Result svcCreateEvent(Handle *h, int t) { (void)h; (void)t; return 0; }
void svcSleepThread(s64 n) { (void)n; } static void (*s_wait)(s64);
Result svcWaitSynchronization(Handle h, s64 n) { (void)h; if (s_wait) s_wait(n); return 0; }
Result svcCloseHandle(Handle h) { (void)h; return 0; } Result svcGetSystemInfo(s64 *o, u32 a, s32 b) { (void)a; (void)b; *o = 0; return 0; }
static const int *s_script; // what the main thread gets: a notification, or -1 for the timer
Result svcReplyAndReceive(s32 *i, const Handle *h, s32 n, Handle r) { (void)h; (void)r; assert(n == 3); if (!s_script || !*s_script) return -1; *i = *s_script < 0 ? 2 : 0; s_script += *s_script < 0; return 0; }
Result svcAcceptSession(Handle *s, Handle p) { (void)s; (void)p; return -1; }
Result svcCreatePort(Handle *s, Handle *c, const char *n, s32 m) { (void)s; (void)c; (void)n; (void)m; return -1; }
Result srvGetServiceHandle(Handle *h, const char *n) { (void)n; *h = 1; return 0; } void srvSetBlockingPolicy(bool b) { (void)b; }
static int s_subs;
Result srvSubscribe(u32 i) { (void)i; s_subs++; return 0; } Result srvUnsubscribe(u32 i) { (void)i; s_subs--; return 0; }
 Result srvReceiveNotification(u32 *i) { *i = (u32)*s_script++; return 0; } Result srvEnableNotification(Handle *h) { (void)h; return 0; }
u64 osGetTime(void) { return 0; } u8 osGetWifiStrength(void) { return 0; } u32 osGetMemRegionFree(int r) { (void)r; return 0; }
Thread threadCreate(void (*f)(void *), void *a, size_t s, int p, int c, bool d) { (void)f; (void)a; (void)s; (void)p; (void)c; (void)d; return 0; }
Result threadJoin(Thread t, u64 n) { (void)t; (void)n; return 0; } FS_Path fsMakePath(int t, const void *p) { return (FS_Path){t, 0, p}; }
// The SD card: only games.txt exists.
Result FSUSER_OpenFile(Handle *h, FS_Archive a, FS_Path p, u32 f, u32 at) { (void)a; (void)at; *h = 7; return f == FS_OPEN_READ && !strcmp(p.data, SS_GAMES_FILE) ? 0 : -1; }
Result FSFILE_Read(Handle h, u32 *g, u64 o, void *b, u32 n) { (void)h; (void)o; (void)n; memcpy(b, "0004000000010100\n0004000000010200\n000400000D051000\n", 51); *g = 51; return 0; }
Result FSFILE_Close(Handle h) { (void)h; return 0; } Result FSFILE_Write(Handle h, u32 *g, u64 o, const void *b, u32 n, u32 f) { (void)h; (void)g; (void)o; (void)b; (void)n; (void)f; return 0; }
Result FSFILE_GetSize(Handle h, u64 *n) { (void)h; *n = 0; return 0; } Result FSUSER_DeleteFile(FS_Archive a, FS_Path p) { (void)a; (void)p; return 0; }
Result FSUSER_RenameFile(FS_Archive a, FS_Path p, FS_Archive b, FS_Path q) { (void)a; (void)p; (void)b; (void)q; return 0; }
Result FSUSER_CreateDirectory(FS_Archive a, FS_Path p, u32 x) { (void)a; (void)p; (void)x; return 0; } Result FSUSER_OpenArchive(FS_Archive *a, int i, FS_Path p) { (void)a; (void)i; (void)p; return 0; }
Result FSUSER_CloseArchive(FS_Archive a) { (void)a; return 0; }

#define A 0x0004000000010100ULL
#define B 0x0004000000010200ULL
#define X 0x0004000000099900ULL // not selected
#define F 0x000400000D051000ULL // selected; it saves in a folder of the SD card (common/folder.h)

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
    assert(!gateTimeFor(0, true));     // a game is waiting: nothing gets uploaded
    assert(gateTimeFor(4, false) && !gateTimeFor(6, false)); // and it isn't kept waiting for a save that won't make it
    assert(askFor(A, 4) == 1);
    gateServerAlive();              // it answers: it gets more time to download the save
    assert(gateTimeFor(10, false) && !gateTimeFor(12, false));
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
// A game that isn't selected is opened in the middle of a pass: it opens at once, what was going up has a while to
// finish, and nothing else gets started.
static void opens(void)
{
    assert(gateTimeFor(100, true) && ask(X) == 0 && !gateTimeFor(0, true) && !gateTimeFor(0, false));
    assert(!gateCancelled()); mockTick += PLAY_GRACE - SEC; assert(!gateCancelled()); mockTick += SEC; assert(gateCancelled());
}
static void opensLong(void) { s_left = 31; assert(ask(X) == 0 && gateCancelled()); s_left = 0; } // that one won't finish
static void opensApp(void) { assert(ask(SS_APP_TID) == 0 && gateTimeFor(100, true)); mockTick += 100 * SEC; assert(!gateCancelled()); }
static void slowOpen(void) { s_rate = 29 * 1024; assert(!gateTimeFor(0, true) && gateTimeFor(0, false)); s_rate = 31 * 1024; assert(gateTimeFor(0, true)); s_rate = 0; }
static void stopped(void)
{
    bool app = true;
    assert(!gateCancelled()); mockCmd[0] = IPC_MakeHeader(SS_CMD_STOP, 0, 0); handleCommand(&app); assert(mockCmd[1] == 0 && gateCancelled());
}
static void idleNoWrite(void) { assert(!gateCanWrite() && !gateTake(A, true)); assert(gateTake(A, false)); gateDrop(); }
static void idleQuiet(void) { assert(!gateCanWrite() && !gateTake(A, false)); }

static void folderClosed(void) { assert(gateTake(F, true)); gateDrop(); }
static void folderOpen(void) { assert(!gateTake(F, true) && !gateTake(F, false) && gateTake(B, true)); gateDrop(); }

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
static void askedAgain(void) { sleepAsked(); }
static int lives(u32 secs) { s_lives = 0; for (u32 i = 0; i < secs; i += 5) { mockTick += 5 * SEC; live(false, false); } return s_lives; }

// The worker's loop, second by second: with A open, the lid closes at 100 s and opens at 200 s.
static u64 s_from;
static u32 s_rounds, s_syncedAt[8], s_answeredAt, s_readAt;
static u32 secs(void) { return (u32)((mockTick - s_from) / SEC); }
static bool s_wakes = true;
static void lidRead(void) { s_readAt = secs(); if (s_late && s_paused) { mockTick += s_late * SEC; const int timer[] = {-1, 0}; s_script = timer; serve(1, 2); assert(gateCancelled() && s_answers == (s_late == SLEEP_MAX_MS / 1000)); } mockTick += 2 * SEC; }
static void lid(s64 ns)
{
    static int before;
    if (!s_rounds++) { s_from = mockTick; before = s_syncs; }
    if (s_syncs != before) { before = s_syncs; for (u32 i = 0; i < 8; i++) if (!s_syncedAt[i]) { s_syncedAt[i] = secs(); break; } }
    if (s_answers && !s_answeredAt) s_answeredAt = secs();
    u32 was = secs();
    mockTick += (u64)ns * (SEC / 1000000) / 1000;
    if (was < 100 && secs() >= 100) { s_mark = 50; s_what = LIVE_UPLOADED; const int asked[] = {NOTIF_SLEEP, 0}; s_script = asked; serve(1, 2); }
    if (was < 200 && secs() >= 200) { const int opened[] = {NOTIF_AWAKE, 0}; s_open = true; s_script = opened; if (s_wakes) serve(1, 2); }
    if (secs() > 400) g_quit = true;
}
static void theLid(int late, SsResult r) // late: how many seconds the upload takes
{
    s_app = A; s_pid++; s_mark = 49; s_what = LIVE_SAME; s_late = late; s_result = r; s_during = lidRead; s_wait = lid;
    s_held = 0; s_rounds = s_answers = s_answeredAt = s_readAt = 0; memset(s_syncedAt, 0, sizeof(s_syncedAt)); g_quit = false; s_timers = 0;
    worker(NULL);
    assert(s_answers == 1 && g_sleep == SLEEP_NO && s_timers == 1 + (late == SLEEP_CUT_MS / 1000));
    assert(s_answeredAt >= 100 && s_answeredAt <= (u32)(late ? 115 + late : 108));
    assert(s_rounds < 130); // no spinning
    assert(s_holds == 0 && s_held == 1 && !g_late);
    s_wait = NULL; s_during = NULL; s_result = SS_OK; s_open = false; s_late = 0;
}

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
    // A Wi-Fi that leads nowhere: the first game waits in vain, the next ones don't. Unless it was just slow.
    s_result = SS_CANCELLED; mockTick += LAUNCH_WINDOW; assert(ask(A) == 1); s_during = slowPre; run(); mockTick += LAUNCH_WINDOW + SEC; assert(ask(A) == 0);
    mockTick += DOWN_MEMORY; assert(ask(A) == 1); s_during = alivePre; run(); mockTick += LAUNCH_WINDOW + SEC; assert(ask(A) == 1);
    s_during = NULL; s_result = SS_OK; g_pre.state = PRE_NONE; mockTick += LAUNCH_WINDOW + SEC;

    s_during = opens; doSync(OP_IDLE, 0); assert(!gateCancelled() && launching()); appear(X); assert(!launching());
    s_during = slowOpen; doSync(OP_IDLE, 0); s_app = 0; refreshRunning("t");
    s_during = opensLong; doSync(OP_IDLE, 0); g_launchTid = 0; s_during = opensApp; doSync(OP_IDLE, 0); assert(!launching()); g_launchTid = 0; s_during = NULL;

    // Retries: without Wi-Fi, often; if it is rejected, less and less, up to one an hour.
    #define NEXT(r, secs) do { s_result = r; s_pend = true; doSync(OP_IDLE, 0); assert(g_nextSync == mockTick + (secs) * SEC); } while (0)
    g_backoff = 0; NEXT(SS_ERR_NET, 15); NEXT(SS_OFFLINE, 30); for (int i = 0; i < 5; i++) doSync(OP_IDLE, 0); NEXT(SS_ERR_NET, 300);
    g_backoff = 0; NEXT(SS_ERR_SERVER, 60); NEXT(SS_ERR_SERVER, 240); NEXT(SS_ERR_SERVER, 960); NEXT(SS_ERR_SERVER, 3600); NEXT(SS_ERR_SERVER, 3600); NEXT(SS_ERR_NET, 300);
    s_result = SS_OK; s_pend = false; doSync(OP_IDLE, 0); assert(g_nextSync == mockTick + IDLE_SYNC); g_downUntil = 0; g_due = false;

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
    // The user cancels it: that pass ends, no other one starts on its own at once, and the next one is a normal one.
    s_during = stopped; doSync(OP_APP, 0); assert(!gateCancelled() && g_nextSync >= mockTick + IDLE_SYNC);
    s_during = NULL; mockCmd[0] = IPC_MakeHeader(SS_CMD_STOP, 0, 0); handleCommand(&app); assert(!g_stop); // there was nothing to stop
    g_ssNow.fin = 9; g_ssNow.last[1].tid = 7; g_ssNow.last[7].status = ST_OK; g_ssMoved = 5;
    mockCmd[0] = IPC_MakeHeader(SS_CMD_PROGRESS, 0, 0); handleCommand(&app);
    assert(mockCmd[2] == 9 && mockCmd[5] == 5 && mockCmd[9] == 7 && mockCmd[22] == ST_OK && mockCmd[0] >> 16 == SS_CMD_PROGRESS);
    g_appSessions = 0; g_appAsked = false;
    g_hook = true; g_quietUntil = mockTick + SEC; s_during = idleQuiet; doSync(OP_IDLE, 0); // just booted

    // The first notification: only once it is set up, starts on its own and has managed to sync.
    s_during = NULL; s_hellos = 0; g_paired = true;
    g_hook = false; doSync(OP_IDLE, 0); g_hook = true; g_paired = false; doSync(OP_IDLE, 0); g_paired = true;
    s_result = SS_ERR_NET; doSync(OP_IDLE, 0); s_result = SS_OK; doSync(OP_APP, 0); assert(s_hellos == 0);
    g_paired = true; doSync(OP_IDLE, 0); assert(s_hellos == 1);
    // A new Luma is looked for only when nobody is waiting: not in a game, nor on closing the lid, nor from the app.
    s_watches = 0;
    doSync(OP_APP, 0); doSync(OP_PRE, A); g_run.active = true; doSync(OP_IDLE, 0); g_run.active = false;
    g_sleep = SLEEP_ASKED; doSync(OP_IDLE, 0); g_sleep = SLEEP_NO; g_hook = false; doSync(OP_IDLE, 0); g_hook = true; assert(s_watches == 0);
    doSync(OP_IDLE, 0); assert(s_watches == 1);

    // The save of the open game. First look after 30 s; then every minute, but it is only read if it has changed.
    g_quietUntil = 0; mockTick += 100 * SEC; s_during = whileOpen; g_paired = g_live = true; s_mark = 1;
    s_app = 0; refreshRunning("t"); assert(lives(120) == 0);
    appear(X); assert(lives(120) == 0);
    s_app = 0; refreshRunning("t"); appear(A); assert(lives(30) == 0 && lives(5) == 1 && lives(600) == 0);
    s_mark = 2; s_what = LIVE_UPLOADED; assert(lives(65) == 1);
    s_mark = 3; assert(lives(890) == 0 && lives(15) == 1);         // at most one upload every 15 minutes
    s_mark = 4; s_battery = 2; assert(lives(60) == 0); s_battery = 1; assert(lives(5) == 1); // except when it starts blinking
    s_mark = 5; assert(lives(60) == 0);                            // and only once
    s_lives = 0; live(true, true); assert(s_lives == 1 && s_paused); live(true, true); assert(s_lives == 1); // or on closing the lid
    s_mark = 6; assert(lives(890) == 0); s_what = LIVE_MOVING; assert(lives(10) == 1 && !s_paused && lives(5) == 1); // saving right now
    s_result = SS_ERR_NET; s_what = LIVE_LATER; assert(lives(5) == 1 && lives(55) == 0 && lives(5) == 1 && lives(115) == 0 && lives(5) == 1);
    s_result = SS_OK; s_what = LIVE_SAME; assert(lives(300) == 1 && lives(300) == 0);
    s_mark = 0; assert(lives(900) >= 3 && lives(3600) <= 13);      // there is no way to know without reading it: less and less often
    g_live = false; assert(lives(900) == 0); live(true, true); assert(s_lives == 0); g_live = true;
    s_during = whileOpenAsked; assert(lives(300) >= 1); g_pre.state = PRE_NONE; g_launchTid = 0;
    assert(!gateTake(A, false) && !gateTake(A, true));    // outside of that, still untouchable
    assert(gatePlayed(A) == plNow() && gatePlayed(B) == 0);
    u32 closed = plNow(); s_app = 0; refreshRunning("t"); mockTick += 500 * SEC; assert(gatePlayed(A) == closed);

    // A save in a folder of the SD card: with anything open, only the app and the launch of its own game may touch it.
    g_quietUntil = 0; g_launchTid = 0; mockTick += LAUNCH_WINDOW + SEC;
    s_during = folderClosed; doSync(OP_IDLE, 0);
    appear(X); s_during = folderOpen; doSync(OP_IDLE, 0); s_during = folderClosed; doSync(OP_APP, 0);
    s_app = 0; refreshRunning("t"); assert(ask(F) == 1); run(); assert(ask(F) == 0);
    s_during = whileOpen; s_mark = 7; appear(F); assert(lives(600) == 0); s_app = 0; refreshRunning("t"); mockTick += LAUNCH_WINDOW + SEC;

    // Slow Wi-Fi: nothing while playing, but it does go up on opening the lid, or with the battery running out.
    s_during = whileOpen; s_what = LIVE_UPLOADED; s_rate = 29 * 1024; s_mark = 20; s_battery = 5; appear(A); assert(lives(3600) == 0);
    s_lives = 0; live(true, false); assert(s_lives == 1); s_mark = 21; s_battery = 1; assert(lives(5) == 1); s_battery = 5;
    s_mark = 22; s_rate = 31 * 1024; assert(lives(905) == 1);
    s_mark = 23; s_what = LIVE_SLOW; s_lives = 0; live(true, true); s_what = LIVE_UPLOADED; live(true, false); assert(s_lives == 2); // it didn't fit on closing the lid: it is still pending
    s_rate = 0; s_app = 0; refreshRunning("t"); mockTick += LAUNCH_WINDOW + SEC;

    // It is opened again while the console waits: it goes on at once, and syncs in a while. If it was never seen closed, that means nothing.
    g_op = OP_IDLE; s_answers = 0; g_awake = false; sleepAsked(); sleepTick(); assert(s_answers == 0 && !gateCancelled());
    s_open = true; sleepTick(); assert(s_answers == 1 && gateCancelled() && g_awake); g_awake = g_late = false;
    sleepAsked(); sleepTick(); assert(s_answers == 1 && !gateCancelled()); mockTick += SLEEP_CUT_MS / 1000 * SEC; sleepTick(); assert(s_answers == 1 && gateCancelled());
    mockTick += 3 * SEC; sleepTick(); assert(s_answers == 2 && gateCancelled() && !g_awake);
    s_open = g_late = false; g_appSessions = 1; sleepAsked(); assert(s_answers == 2 && gateCancelled() && sleepAnswer()); g_op = OP_NONE; sleepAsked(); assert(s_answers == 4); g_appSessions = 0; g_late = false; // in the app the console doesn't sleep

    // Opened while the console was waiting: if it went to sleep then, nothing would wake it up.
    s_stays = 0; g_op = OP_IDLE; g_awake = false;
    sleepAsked(); assert(sleepAnswer() && s_stays == 0 && !g_awake);                      // closed: to sleep
    sleepAsked(); s_open = true; assert(sleepAnswer() && s_stays == 1 && g_awake);        // opened right when it finished
    g_awake = s_open = false; sleepAsked(); s_open = true; sleepTick(); assert(s_stays == 2 && g_awake && !sleepAnswer()); // or halfway
    g_awake = g_late = false; sleepAsked(); assert(sleepAnswer() && s_stays == 2 && !g_awake); // asked with the lid open: not because of it
    s_open = false; g_op = OP_NONE;
    // Told to sleep: nothing gets started, and what was under way is cut off. From the app, yes: then it isn't asleep.
    s_during = NULL; g_op = OP_IDLE; sleepAsked(); assert(sleepAnswer() && g_shut && gateCancelled()); int had = s_syncs;
    doSync(OP_IDLE, 0); assert(s_syncs == had); doSync(OP_APP, 0); assert(s_syncs == had + 1); g_shut = false; doSync(OP_IDLE, 0); assert(s_syncs == had + 2);
    // Asked again while it was answering the one before: that one doesn't get lost.
    s_twice = true; g_op = OP_IDLE; s_answers = 0; sleepAsked(); sleepAnswer(); assert(g_sleep == SLEEP_ASKED && s_answers == 1 && sleepAnswer() && s_answers == 2 && g_sleep == SLEEP_NO);
    g_awake = true; sleepAsked(); assert(!g_awake && sleepAnswer()); g_shut = false; g_op = OP_NONE; // what was said before closing it doesn't count
    // The lid: exactly one answer, sooner or later.
    assert(gateTimeFor(1000, true));
    g_op = OP_IDLE; sleepAsked(); assert(!g_late && gateTimeFor(0, true) && gateTimeFor(SLEEP_SEND - 1, true) && !gateTimeFor(SLEEP_SEND, true));
    mockTick += 10 * SEC; assert(gateTimeFor(SLEEP_SEND - 11, true) && !gateTimeFor(SLEEP_SEND - 10, true)); assert(sleepAnswer());
    s_left = SLEEP_CUT_MS / 1000 + 1; s_answers = 0; sleepAsked(); assert(s_answers == 0 && gateCancelled());  // it is uploading one that won't make it: cut off, without answering yet
    mockTick += 2 * SEC; sleepTick(); assert(s_answers == 0); mockTick += SEC; sleepTick(); assert(s_answers == 1); // and it has 3 s to let go
    s_left = SLEEP_CUT_MS / 1000; sleepAsked(); assert(s_answers == 1 && !gateCancelled() && sleepAnswer()); s_left = 0; g_op = OP_NONE;
    s_during = NULL; s_answers = s_timers = 0;
    g_due = false; sleepAsked(); assert(s_answers == 1 && s_timers == 0 && !sleepAnswer());         // nothing to upload: right away
    appear(X); sleepAsked(); assert(s_answers == 2 && s_timers == 0);
    s_app = 0; refreshRunning("t"); appear(A); sleepAsked(); assert(s_answers == 2 && s_timers == 1 && g_sleep == SLEEP_ASKED);
    assert(sleepAnswer() && s_answers == 3 && !sleepAnswer() && s_answers == 3);    // the worker or the timer, whoever comes first
    g_live = false; sleepAsked(); assert(s_answers == 4 && s_timers == 1);
    g_op = OP_IDLE; sleepAsked(); assert(s_answers == 4 && s_timers == 2 && sleepAnswer()); g_op = OP_NONE; g_live = true;
    s_mute = true; sleepAsked(); sleepAnswer(); assert(g_sleep == SLEEP_ASKED && s_timers == 4); sleepTick(); assert(g_sleep == SLEEP_ASKED && s_timers == 5); // it couldn't be said: again
    s_mute = false; assert(sleepAnswer() && s_answers == 6 && g_sleep == SLEEP_NO);
    // It is only listened to if it is going to be used, and never beyond what sm allows (17 with the one for opening).
    g_canSleep = true; s_subs = 0; watchSleep(true); watchSleep(true); assert(s_subs == 2 && s_subs + 1 + NOTIF_APP_ENDS <= 17); watchSleep(false); assert(s_subs == 0);
    s_app = 0; refreshRunning("t");
    theLid(0, SS_OK); assert(s_syncedAt[0] >= 205 && s_syncedAt[0] <= 215 && !s_syncedAt[1]); // on opening it, once
    theLid(SLEEP_CUT_MS / 1000, SS_OK);                         // it takes too long: it is cut off, and the worker answers once the network is free
    theLid(SLEEP_MAX_MS / 1000, SS_OK);                         // it is stuck: the main thread answers, and only once
    s_wakes = false; theLid(0, SS_OK); s_wakes = true; assert(s_syncedAt[0] >= 205 && s_syncedAt[0] <= 220); // nobody says that it is awake
    theLid(0, SS_ERR_NET); assert(s_syncedAt[4] && s_syncedAt[6] < 290 && !s_syncedAt[7]); // the Wi-Fi isn't back yet: a few tries
    // The game was closed and the lid right after it: it also waits, with the Wi-Fi held.
    s_app = A; s_pid++; refreshRunning("t"); g_due = false; s_app = 0; refreshRunning("t"); assert(g_due);
    s_answers = 0; sleepAsked(); assert(s_answers == 0 && sleepAnswer() && s_answers == 1);
    g_shut = false; s_result = SS_OK; doSync(OP_IDLE, 0); assert(!g_due); sleepAsked(); assert(s_answers == 2);
    // Nothing to upload: the main thread answers on its own.
    const int alone[] = {NOTIF_SLEEP, NOTIF_AWAKE, NOTIF_SLEEP, NOTIF_AWAKE, 0}; s_script = alone; s_answers = 0; s_app = 0; refreshRunning("t"); g_quit = g_due = false; serve(1, 2);
    assert(s_answers == 2 && g_awake);
    const int slow[] = {NOTIF_SLEEP, -1, -1, 0}, end[] = {-1, -1, 0}; s_script = slow; s_answers = 0; appear(A); serve(1, 2); assert(s_answers == 0);
    mockTick += SLEEP_MAX_MS / 1000 * SEC; s_script = end; serve(1, 2); assert(s_answers == 1);
    s_app = 0; refreshRunning("t");

    // A save that keeps failing rests until something changes, but not if the user asks.
    s_mark = 7; g_op = OP_IDLE; assert(gateTired(B, 3) == SS_OK); gateOutcome(B, 3, SS_ERR_SERVER);
    assert(gateTired(B, 3) == SS_ERR_SERVER && gateTired(X, 3) == SS_OK && gateTired(B, 4) == SS_OK);
    s_mark = 8; assert(gateTired(B, 3) == SS_OK); s_mark = 7; g_op = OP_APP; assert(gateTired(B, 3) == SS_OK); g_op = OP_IDLE;
    // A minute, then four, and no more than an hour: it may have been just a bad moment of the server.
    mockTick += 60 * SEC; assert(gateTired(B, 3) == SS_OK); gateOutcome(B, 3, SS_ERR_IO); mockTick += 239 * SEC; assert(gateTired(B, 3) == SS_ERR_IO); mockTick += SEC; assert(!gateTired(B, 3));
    for (int i = 0; i < 9; i++) gateOutcome(B, 3, SS_ERR_IO);
    mockTick += 3599 * SEC; assert(gateTired(B, 3)); mockTick += SEC; assert(!gateTired(B, 3));
    gateOutcome(B, 4, SS_ERR_IO); mockTick += 60 * SEC; assert(!gateTired(B, 4)); // something new: from the start
    for (u32 i = 0; i < 9; i++) gateOutcome(100 + i, 1, SS_ERR_SERVER);
    assert(gateTired(108, 1) && gateTired(101, 1)); gateOutcome(108, 1, SS_OK); assert(!gateTired(108, 1));
    gateOutcome(B, 3, SS_ERR_IO); g_op = OP_NONE; appear(B); s_app = 0; refreshRunning("t"); g_op = OP_IDLE; assert(gateTired(B, 3) == SS_OK); g_op = OP_NONE; // it has been played

    s_during = NULL; s_media = MEDIATYPE_GAME_CARD; appear(A); // the cartridge neither blocks nor syncs
    assert(g_run.active && g_run.tid == 0);
    puts("gate: OK");
    return 0;
}
