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
static bool s_paused;
SsResult ssSync(uint64_t only, bool *pending) { (void)only; s_syncs++; s_paused = false; *pending = false; if (s_during) s_during(); return s_result; }
static SsLive s_what = LIVE_SAME;
SsResult ssLive(uint64_t tid, bool paused, SsLive *what) { (void)tid; s_paused = paused; *what = s_what; if (s_during) s_during(); return s_result; }
static u32 s_mark, s_battery = 5, s_answers, s_timers;
static bool s_mute;
u32 plSaveMark(u64 tid) { (void)tid; return s_mark; }
u32 plNow(void) { return (u32)(mockTick / SEC); }
int plBattery(void) { return (int)s_battery; }
static int s_holds, s_held;
static bool s_late;
void plNetHold(void) { s_holds++; s_held++; } void plNetLetGo(void) { s_holds--; } const char *netFailed(void) { return ""; }
bool plSleepReply(void) { assert(s_holds == 0 || s_late); s_answers += !s_mute; return !s_mute; }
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
static int lives(u32 secs) { s_lives = 0; for (u32 i = 0; i < secs; i += 5) { mockTick += 5 * SEC; live(false, false); } return s_lives; }

// The worker's loop, second by second: with A open, the lid closes at 100 s and opens at 200 s.
static u64 s_from;
static u32 s_rounds, s_syncedAt[8], s_answeredAt, s_readAt;
static u32 secs(void) { return (u32)((mockTick - s_from) / SEC); }
static void lidRead(void) { s_readAt = secs(); if (s_late && s_paused) { mockTick += 20 * SEC; const int timer[] = {-1, 0}; s_script = timer; serve(1, 2); assert(gateCancelled()); } mockTick += 2 * SEC; }
static void lid(s64 ns)
{
    static int before;
    if (!s_rounds++) { s_from = mockTick; before = s_syncs; }
    if (s_syncs != before) { before = s_syncs; for (u32 i = 0; i < 8; i++) if (!s_syncedAt[i]) { s_syncedAt[i] = secs(); break; } }
    if (s_answers && !s_answeredAt) s_answeredAt = secs();
    u32 was = secs();
    mockTick += (u64)ns * (SEC / 1000000) / 1000;
    if (was < 100 && secs() >= 100) { s_mark = 50; s_what = LIVE_UPLOADED; const int asked[] = {NOTIF_SLEEP, 0}; s_script = asked; serve(1, 2); }
    if (was < 200 && secs() >= 200) { const int opened[] = {NOTIF_AWAKE, 0}; s_script = opened; serve(1, 2); }
    if (secs() > 400) g_quit = true;
}
static void theLid(bool late, SsResult r)
{
    s_app = A; s_pid++; s_mark = 49; s_what = LIVE_SAME; s_late = late; s_result = r; s_during = lidRead; s_wait = lid;
    s_held = 0; s_rounds = s_answers = s_answeredAt = s_readAt = 0; memset(s_syncedAt, 0, sizeof(s_syncedAt)); g_quit = false; s_timers = 0;
    worker(NULL);
    assert(s_answers == 1 && g_sleep == SLEEP_NO && s_timers == 1);
    assert(s_answeredAt >= 100 && s_answeredAt <= (late ? 135 : 108));
    assert(s_rounds < 130); // no spinning
    assert(s_holds == 0 && s_held == 1 && !g_late);
    s_wait = NULL; s_during = NULL; s_result = SS_OK;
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

    // The lid: exactly one answer, sooner or later.
    s_during = NULL; s_answers = s_timers = 0;
    g_due = false; sleepAsked(); assert(s_answers == 1 && s_timers == 0 && !sleepAnswer());         // nothing to upload: right away
    appear(X); sleepAsked(); assert(s_answers == 2 && s_timers == 0);
    s_app = 0; refreshRunning("t"); appear(A); sleepAsked(); assert(s_answers == 2 && s_timers == 1 && g_sleep == SLEEP_ASKED);
    assert(sleepAnswer() && s_answers == 3 && !sleepAnswer() && s_answers == 3);    // the worker or the timer, whoever comes first
    g_live = false; sleepAsked(); assert(s_answers == 4 && s_timers == 1);
    g_op = OP_IDLE; sleepAsked(); assert(s_answers == 4 && s_timers == 2 && sleepAnswer()); g_op = OP_NONE; g_live = true;
    s_mute = true; sleepAsked(); sleepAnswer(); assert(g_sleep == SLEEP_ASKED && s_timers == 4); // it couldn't be said: again
    s_mute = false; assert(sleepAnswer() && s_answers == 6 && g_sleep == SLEEP_NO);
    // It is only listened to if it is going to be used, and never beyond what sm allows (17 with the one for opening).
    g_canSleep = true; s_subs = 0; watchSleep(true); watchSleep(true); assert(s_subs == 2 && s_subs + 1 + NOTIF_APP_ENDS <= 17); watchSleep(false); assert(s_subs == 0);
    s_app = 0; refreshRunning("t");
    theLid(false, SS_OK); assert(s_syncedAt[0] >= 205 && s_syncedAt[0] <= 215 && !s_syncedAt[1]); // on opening it, once
    theLid(true, SS_OK);                       // it takes too long: the main thread answers, and only once
    theLid(false, SS_ERR_NET); assert(s_syncedAt[4] && s_syncedAt[6] < 290 && !s_syncedAt[7]); // the Wi-Fi isn't back yet: a few tries
    // The game was closed and the lid right after it: it also waits, with the Wi-Fi held.
    s_app = A; s_pid++; refreshRunning("t"); g_due = false; s_app = 0; refreshRunning("t"); assert(g_due);
    s_answers = 0; sleepAsked(); assert(s_answers == 0 && sleepAnswer() && s_answers == 1);
    s_result = SS_OK; doSync(OP_IDLE, 0); assert(!g_due); sleepAsked(); assert(s_answers == 2);
    // Nothing to upload: the main thread answers on its own.
    const int alone[] = {NOTIF_SLEEP, NOTIF_AWAKE, NOTIF_SLEEP, 0}; s_script = alone; s_answers = 0; s_app = 0; refreshRunning("t"); g_quit = g_due = false; serve(1, 2);
    assert(s_answers == 2 && g_awake);
    const int slow[] = {NOTIF_SLEEP, -1, -1, 0}; s_script = slow; s_answers = 0; appear(A); serve(1, 2); assert(s_answers == 1);
    s_app = 0; refreshRunning("t");

    s_during = NULL; s_media = MEDIATYPE_GAME_CARD; appear(A); // the cartridge neither blocks nor syncs
    assert(g_run.active && g_run.tid == 0);
    puts("gate: OK");
    return 0;
}
