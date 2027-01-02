// Resume - sysmodule.
//
// Main thread: drains the system notifications and serves the "SaveSync" port (the
// modified pm and the app). Nothing slow here: if the notification queue fills up (16),
// Luma's pm aborts the system.
// Worker thread: SD card, saves and network.
//
// Rule: a save is only touched if its game is neither open nor opening, and it is only
// WRITTEN when nobody can open it unexpectedly: with the modified pm (which asks before
// every game) or while the app is in the foreground, taking the game's place.
//
// The exception is live(): the save of the open game is read, never written, to upload it now and
// then, when the battery runs low and when the lid is closed. For that last one the console is
// kept awake for a moment: whatever happens, SLEEP_MAX later it is told to go ahead.

#include <3ds.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "engine.h"
#include "folder.h"
#include "gate.h"
#include "luma.h"
#include "net.h"
#include "plat.h"

#define NOTIF_TERMINATE  0x100u
#define NOTIF_APP_START  0x10Cu
#define NOTIF_APP_END    0x110u // 0x110-0x11F depending on how the game was launched
#define NOTIF_APP_ENDS   14     // up to 0x11D: see main()
#define NOTIF_SLEEP      0x101u // the lid has been closed: it waits for everyone's answer
#define NOTIF_AWAKE      0x106u
#define LOG_MAX_BYTES    (256 * 1024)
#define SEC              ((u64)SYSCLOCK_ARM11)
#define PRE_FIRST        (5 * SEC)   // how long a game waits for the server to answer
#define PRE_BUDGET       (15 * SEC)  // and, if it has answered, for the save to download
#define DOWN_MEMORY      (330 * SEC) // if it wasn't answering less than this ago, don't even try. Longer than RETRY_MAX: in the HOME menu it is never out of date
#define PLAY_GRACE       (30 * SEC)  // what was being synced when a game is opened has this long to finish
#define LAUNCH_WINDOW    (60 * SEC)  // a game with permission may take a while to show up
#define BOOT_QUIET       (20 * SEC)  // at boot one may already be opening
#define IDLE_SYNC        (600 * SEC)
#define RETRY_MIN        15
#define RETRY_MAX        300
#define REJECTED_MIN     60          // it isn't the Wi-Fi, so insisting hardly helps, and each time the whole save may go up
#define REJECTED_MAX     3600
#define LIVE_FIRST       (30 * SEC)  // don't get in the way while the game loads
#define LIVE_LOOK        60          // seconds between looks; longer each time there is no use
#define LIVE_LOOK_MAX    300
#define LIVE_COOLDOWN    (900 * SEC) // between two uploads
#define LIVE_SETTLE      (5 * SEC)   // it was saving right now
#define SLEEP_MAX_MS     63000       // how long the console waits, at most, to go to sleep
#define SLEEP_TICK_MS    500         // and how often it looks at whether the lid has been opened meanwhile
#define SLEEP_CUT_MS     60000       // what is still going up by then is cut off: the network has to be let go of before sleeping
#define SLEEP_SEND       55          // seconds of those that an upload may take
#define SHUT_LOOK        (5 * SEC)   // with the lid closed nothing is done, other than looking at whether it has been opened
#define LIVE_SLOW_RATE   (30 * 1024) // bytes per second: with less, the Wi-Fi is left for the game being played
#define AWAKE_WAIT       (6 * SEC)   // the Wi-Fi takes a while to come back
#define AWAKE_OFFLINE    (3 * SEC)   // still without it: asking is cheap
#define AWAKE_RETRY      (10 * SEC)
#define AWAKE_GIVE_UP    (70 * SEC)

// ---- Minimal startup: no APT, HID or application heap ----

// This heap provides the main stack (libctru would use 32 KB unless told otherwise), the
// worker's, and the little the network asks for. tests/emu_module.c checks that it fits.
#define WORKER_STACK 0x6000
u32 __stacksize__ = 0x4000;
static u8 g_heap[0x4000 + WORKER_STACK + 0x6000] __attribute__((aligned(16)));

void __system_allocateHeaps(void)
{
    extern char *fake_heap_start, *fake_heap_end;
    fake_heap_start = (char *)g_heap;
    fake_heap_end = (char *)g_heap + sizeof(g_heap);
}

void __appInit(void)
{
    if (R_FAILED(srvInit()) || R_FAILED(fsInit())) svcExitProcess();
}

void __appExit(void)
{
    fsExit();
    srvExit();
}

// ---- State shared by the two threads (g_lock) ----

typedef enum { OP_NONE, OP_IDLE, OP_APP, OP_PRE, OP_LIVE } Op;
typedef enum { PRE_NONE, PRE_ASKED, PRE_RUNNING, PRE_DONE } PreState;

static LightLock g_lock;
static Handle g_wake;
static volatile bool g_quit;

static SsGameList g_games;                               // selected ones
static bool g_paired, g_hook, g_unfinished;               // g_unfinished: a write was left halfway
static struct { bool active; u32 pid; u64 tid; } g_run;  // open game according to pm
static u64 g_launchTid, g_launchUntil;                   // allowed to open, not seen yet
static u64 g_busyTid;                                    // save the worker has open
static struct { PreState state; u64 tid, start, deadline, lastAsk; } g_pre;
static Op g_op;
static int g_appSessions;
static bool g_appAsked, g_reload;
static bool g_stop;                                      // the user has cancelled the pass in the app
static u32 g_rounds, g_lastResult;
static u64 g_quietUntil;
static u64 g_downUntil;                                  // the server wasn't answering just now
static bool g_answered;                                  // in this pass it has
static u64 g_opened;                                     // a game has been opened in the middle of a pass: when its time is up
static u32 g_epoch;                                      // see plAppEpoch

static bool g_live;                                      // see SS_NOLIVE_FILE
static Handle g_timer;
static bool g_canSleep;                                  // the timer works: without it, better not to get in the way
static enum { SLEEP_NO, SLEEP_ASKED, SLEEP_ANSWERING } g_sleep; // the console is waiting for us
static u64 g_sleepAt;                                    // since when
static bool g_lidKnown;                                  // it was seen closed: if it is then seen open, it has been opened
static bool g_awake;                                     // the lid has just been opened
static bool g_due;                                       // a game has been closed and its save hasn't gone up yet
static bool g_late;                                      // the console can't wait any longer: cut it off
static bool g_shut;                                      // it has been told to sleep: nothing gets started until the lid opens
static struct { u64 tid; u32 version, mark, tries; u64 until; SsResult why; } g_tired[8]; // see gateTired
static u32 g_tiredNext;
static struct { u64 tid; u32 when; } g_played[8];
static u32 g_playedNext;

static bool g_eventSeen;
static u32 g_eventId;

static u64 now(void) { return svcGetSystemTick(); }

static bool canWriteLocked(void) { return g_op != OP_LIVE && (g_op == OP_PRE || g_appSessions > 0 || (g_hook && now() >= g_quietUntil)); }

bool gateCanWrite(void)
{
    LightLock_Lock(&g_lock);
    bool ok = canWriteLocked();
    LightLock_Unlock(&g_lock);
    return ok;
}

static bool preExpired(void) { return g_pre.state != PRE_RUNNING || now() >= g_pre.deadline; }

static void refreshRunning(const char *why);

bool gateTake(u64 tid, bool write)
{
    refreshRunning("comprobacion");
    LightLock_Lock(&g_lock);
    bool ok = !(g_run.active && g_run.tid == tid) && !(g_launchTid == tid && now() < g_launchUntil);
    if (g_op == OP_LIVE) ok = !write && g_run.active && g_run.tid == tid; // the open one, and only to read it
    else if (g_op == OP_PRE) ok = ok && !preExpired();
    else if (g_op == OP_IDLE) {
        ok = ok && now() >= g_quietUntil;
        // On the SD card the console doesn't keep anyone out, and the game may be open under another number:
        // the ones launched from the Homebrew Launcher have the one of the app that lent them its place.
        if (ssFolder(tid)) ok = ok && !g_run.active;
    }
    if (write) ok = ok && canWriteLocked();
    if (ok) g_busyTid = tid;
    LightLock_Unlock(&g_lock);
    return ok;
}

void gateDrop(void)
{
    LightLock_Lock(&g_lock);
    g_busyTid = 0;
    LightLock_Unlock(&g_lock);
}

bool gateCancelled(void)
{
    LightLock_Lock(&g_lock);
    bool yes = g_quit || (g_stop && (g_op == OP_APP || g_op == OP_IDLE)) || ((g_late || g_shut) && (g_op == OP_LIVE || g_op == OP_IDLE)) ||
               (g_op == OP_IDLE && g_opened && now() >= g_opened) || (g_op == OP_PRE ? preExpired() : g_pre.state == PRE_ASKED);
    LightLock_Unlock(&g_lock);
    return yes;
}

// Before opening a game nothing is uploaded: it only waits for what it may need, a newer save, and only if it
// arrives in time. What it had pending goes up when it closes. With the lid closing, only what there is time for.
// And the Wi-Fi is for the game being played: when one is opened nothing else gets started, and if it is slow,
// nothing of the others goes up on opening the lid.
bool gateTimeFor(u32 secs, bool up)
{
    LightLock_Lock(&g_lock);
    bool yes = true;
    if (g_op == OP_PRE) yes = !up && now() + secs * SEC < g_pre.deadline;
    else if (g_sleep == SLEEP_ASKED) yes = now() + secs * SEC < g_sleepAt + SLEEP_SEND * SEC;
    if (g_op == OP_IDLE && (g_opened || (up && g_run.active && g_run.tid != SS_APP_TID && ssRate() && ssRate() < LIVE_SLOW_RATE))) yes = false;
    LightLock_Unlock(&g_lock);
    return yes;
}

void gateServerAlive(void)
{
    LightLock_Lock(&g_lock);
    if (g_pre.state == PRE_RUNNING) g_pre.deadline = g_pre.start + PRE_BUDGET;
    g_downUntil = 0;
    g_answered = true;
    LightLock_Unlock(&g_lock);
}

// A save that the server rejects, or that can't be read, will fail the same way until it changes, and each time the whole
// of it may go up. Until then it is left alone, longer each time, from a minute to an hour; not if the user asks for a sync.
SsResult gateTired(u64 tid, u32 version)
{
    SsResult why = SS_OK;
    LightLock_Lock(&g_lock);
    bool any = false;
    for (u32 i = 0; i < 8 && g_op == OP_IDLE; i++) any |= g_tired[i].tid == tid;
    LightLock_Unlock(&g_lock);
    if (!any) return SS_OK;
    u32 mark = plSaveMark(tid);
    LightLock_Lock(&g_lock);
    for (u32 i = 0; i < 8; i++)
        if (g_tired[i].tid == tid && g_tired[i].version == version && g_tired[i].mark == mark && now() < g_tired[i].until) why = g_tired[i].why;
    LightLock_Unlock(&g_lock);
    return why;
}

static void restedLocked(u64 tid) { for (u32 i = 0; i < 8; i++) if (g_tired[i].tid == tid) g_tired[i].tid = 0; }

void gateOutcome(u64 tid, u32 version, SsResult r)
{
    u32 mark = r != SS_OK ? plSaveMark(tid) : 0;
    LightLock_Lock(&g_lock);
    u32 tries = 0, rest = REJECTED_MIN;
    for (u32 i = 0; i < 8; i++) if (g_tired[i].tid == tid && g_tired[i].version == version && g_tired[i].mark == mark) tries = g_tired[i].tries + 1;
    for (u32 i = 0; i < tries && rest < REJECTED_MAX; i++) rest = rest * 4 > REJECTED_MAX ? REJECTED_MAX : rest * 4;
    restedLocked(tid);
    if (r != SS_OK) {
        u32 i = 0;
        while (i < 8 && g_tired[i].tid) i++;
        if (i == 8) i = g_tiredNext++ % 8;
        g_tired[i].tid = tid; g_tired[i].version = version; g_tired[i].mark = mark;
        g_tired[i].tries = tries;
        g_tired[i].until = now() + rest * SEC; g_tired[i].why = r;
    }
    LightLock_Unlock(&g_lock);
}

u32 gateEpoch(void) { return __atomic_load_n(&g_epoch, __ATOMIC_SEQ_CST); }
static void bumpEpoch(void) { __atomic_add_fetch(&g_epoch, 1, __ATOMIC_SEQ_CST); }

static void playedLocked(u64 tid)
{
    u32 i = 0;
    restedLocked(tid); // it may have saved
    while (i < 8 && g_played[i].tid != tid) i++;
    if (i == 8) i = g_playedNext++ % 8;
    g_played[i].tid = tid;
    g_played[i].when = plNow();
}

u32 gatePlayed(u64 tid)
{
    u32 when = 0;
    LightLock_Lock(&g_lock);
    if (g_run.active && g_run.tid == tid) when = plNow();
    else for (u32 i = 0; i < 8; i++) if (g_played[i].tid == tid) when = g_played[i].when;
    LightLock_Unlock(&g_lock);
    return when;
}

// ---- Sleep ----
//
// Subscribing means having to answer every time, so it is only done if it is going to be used.

static void watchSleep(bool on)
{
    static bool watching;
    if (on == watching || !g_canSleep) return;
    if (on) { srvSubscribe(NOTIF_AWAKE); srvSubscribe(NOTIF_SLEEP); }
    else { srvUnsubscribe(NOTIF_SLEEP); srvUnsubscribe(NOTIF_AWAKE); }
    watching = on;
}

// From either thread; only the first one answers. false: it was already answered.
// What wakes the console is the lid being opened: if that has already happened, it mustn't go to sleep, or it would stay
// asleep with the lid open.
static bool sleepAnswer(void)
{
    LightLock_Lock(&g_lock);
    bool mine = g_sleep == SLEEP_ASKED;
    if (mine) g_sleep = SLEEP_ANSWERING;
    LightLock_Unlock(&g_lock);
    if (!mine) return false;
    bool sent = false, open = false;
    for (int i = 0; i < 20 && !sent; i++) { if (i) svcSleepThread(20 * 1000 * 1000LL); open = g_lidKnown && plLidOpen(); sent = plSleepReply(open); }
    LightLock_Lock(&g_lock);
    if (open) g_awake = true; // nobody else will say so
    bool again = g_sleep != SLEEP_ANSWERING; // it has been asked once more in the meantime: that one is still to be answered
    if (!again) {
        g_sleep = sent ? SLEEP_NO : SLEEP_ASKED;
        if (sent) g_shut = !open;
        else g_sleepAt = now() - SLEEP_MAX_MS * (SEC / 1000); // nothing left to wait for
    }
    LightLock_Unlock(&g_lock);
    if (!sent && !again) svcSetTimer(g_timer, 500 * 1000 * 1000LL, 0); // the console must never be left waiting
    return true;
}

// Not the ones that save in a folder of the SD card: reading a file could make the game fail to write it.
// Those are uploaded when they close.
static bool liveLocked(void)
{
    return g_live && g_paired && g_run.active && g_run.tid && ssListContains(&g_games, g_run.tid) && !ssFolder(g_run.tid);
}

// Going to sleep with the network in use can leave the console locked up (it happened to Luma with its debugger): while
// the worker is using it, it is the worker that answers, once it has let go of it. The main thread only does it for it
// at the very end, if it is stuck.
static void sleepAsked(void)
{
    bool closed = !plLidOpen();
    LightLock_Lock(&g_lock);
    bool busy = g_op != OP_NONE, wait = busy || (g_appSessions == 0 && (liveLocked() || (g_live && g_paired && g_due)));
    // One is going up and won't make it: it is cut off now instead of in a minute. In the app, always: there, while
    // the user is syncing, the app itself doesn't let the console sleep.
    g_late = busy && (g_appSessions > 0 || ((g_op == OP_IDLE || g_op == OP_LIVE) && ssSendLeft() > SLEEP_CUT_MS / 1000));
    g_lidKnown = closed;
    if (closed) g_awake = false; // from the time before
    g_shut = false; // if it asks, it was awake
    g_sleep = SLEEP_ASKED;
    g_sleepAt = now() - (g_late ? SLEEP_CUT_MS * (SEC / 1000) : 0);
    LightLock_Unlock(&g_lock);
    if (!wait || R_FAILED(svcSetTimer(g_timer, SLEEP_TICK_MS * 1000000LL, 0))) sleepAnswer();
}

// The console is waiting. If the lid has been opened again, whoever is playing is looking at a stopped game.
static void sleepTick(void)
{
    bool open = plLidOpen();
    LightLock_Lock(&g_lock);
    bool asked = g_sleep == SLEEP_ASKED;
    u64 waited = now() - g_sleepAt;
    bool back = asked && open && g_lidKnown, late = asked && waited >= SLEEP_CUT_MS * (SEC / 1000), over = waited >= SLEEP_MAX_MS * (SEC / 1000);
    if (back || late) g_late = true;
    LightLock_Unlock(&g_lock);
    if (!asked) return;
    if (!back && !over && R_SUCCEEDED(svcSetTimer(g_timer, SLEEP_TICK_MS * 1000000LL, 0))) return;
    sleepAnswer();
    svcSignalEvent(g_wake);
}

// ---- SD card ----

static FS_Archive g_sd;
FS_Archive gateSd(void) { return g_sd; }
static FS_Path sdPath(const char *p) { return fsMakePath(PATH_ASCII, p); }

static bool fileExists(const char *path)
{
    Handle f;
    if (R_FAILED(FSUSER_OpenFile(&f, g_sd, sdPath(path), FS_OPEN_READ, 0))) return false;
    FSFILE_Close(f);
    return true;
}

static u32 readFile(const char *path, char *buf, u32 cap)
{
    Handle f;
    u32 got = 0;
    if (R_FAILED(FSUSER_OpenFile(&f, g_sd, sdPath(path), FS_OPEN_READ, 0))) return 0;
    if (R_FAILED(FSFILE_Read(f, &got, 0, buf, cap))) got = 0;
    FSFILE_Close(f);
    return got;
}

// Only from the worker; from the main thread, while the worker doesn't exist.
void logV(const char *fmt, va_list ap)
{
    static char line[240];
    u64 time = osGetTime() / 1000; // since 1900
    u32 secs = (u32)(time % 86400), day = (u32)(time / 86400) + 693901; // since March 1st of the year 0
    u32 doe = day % 146097, yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    u32 doy = doe - (365 * yoe + yoe / 4 - yoe / 100), m5 = (5 * doy + 2) / 153, month = m5 < 10 ? m5 + 3 : m5 - 9;
    int n = sniprintf(line, sizeof(line), "%04lu-%02lu-%02lu %02lu:%02lu:%02lu ", day / 146097 * 400 + yoe + (month < 3), month,
                      doy - (153 * m5 + 2) / 5 + 1, secs / 3600, secs / 60 % 60, secs % 60);
    int m = vsniprintf(line + n, sizeof(line) - n - 1, fmt, ap);
    if (m < 0) return;
    n += m;
    if (n > (int)sizeof(line) - 2) n = sizeof(line) - 2;
    line[n++] = '\n';

    Handle f;
    u64 size = 0;
    u32 done;
    if (R_FAILED(FSUSER_OpenFile(&f, g_sd, sdPath(SS_LOG_FILE), FS_OPEN_WRITE | FS_OPEN_CREATE, 0))) return;
    if (R_SUCCEEDED(FSFILE_GetSize(f, &size))) FSFILE_Write(f, &done, size, line, n, FS_WRITE_FLUSH);
    FSFILE_Close(f);
    if (size > LOG_MAX_BYTES) {
        FSUSER_DeleteFile(g_sd, sdPath(SS_LOG_OLD));
        FSUSER_RenameFile(g_sd, sdPath(SS_LOG_FILE), g_sd, sdPath(SS_LOG_OLD));
    }
}

void logLine(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    logV(fmt, ap);
    va_end(ap);
}

static void reloadList(void)
{
    static char text[SS_GAMES_MAX_BYTES];
    static SsGameList l;
    SsConfig cfg;
    ssListParse(&l, text, readFile(SS_GAMES_FILE, text, sizeof(text)));
    bool paired = ssConfigParse(&cfg, text, readFile(SS_CONFIG_FILE, text, sizeof(text)));
    bool unfinished = fileExists(SS_JOURNAL_FILE), live = !fileExists(SS_NOLIVE_FILE);
    watchSleep(live && paired);
    LightLock_Lock(&g_lock);
    g_live = live;
    g_unfinished = unfinished;
    g_games = l;
    g_paired = paired;
    LightLock_Unlock(&g_lock);
}

// ---- pm ----

// pm:dbg is opened and closed each time: it only allows two sessions and Rosalina takes one.
static Result pmDbg(u32 cmdId, u32 out[8])
{
    Handle pm;
    Result res = srvGetServiceHandle(&pm, "pm:dbg");
    if (R_FAILED(res)) return res;
    u32 *cmd = getThreadCommandBuffer();
    cmd[0] = IPC_MakeHeader(cmdId, 0, 0);
    res = svcSendSyncRequest(pm);
    if (R_SUCCEEDED(res)) { memcpy(out, cmd, 32); res = (Result)cmd[1]; }
    else out[0] = 0;
    svcCloseHandle(pm);
    return res;
}

typedef enum { QUERY_RUNNING, QUERY_NONE, QUERY_BUSY } QueryResult;

static QueryResult queryApp(FS_ProgramInfo *info, u32 *pid)
{
    u32 out[8] = {0};
    Result res = pmDbg(0x100, out); // Luma extension: which application is open
    if (out[0] == 0) return QUERY_BUSY;
    memcpy(info, out + 2, sizeof(*info));
    *pid = out[6];
    if (R_SUCCEEDED(res)) return QUERY_RUNNING;
    return R_SUMMARY(res) == RS_NOTFOUND ? QUERY_NONE : QUERY_BUSY;
}

static bool hookPresent(void)
{
    u32 out[8] = {0};
    return R_SUCCEEDED(pmDbg(SS_PM_QUERY, out)) && out[2] == SS_PM_QUERY;
}

static u64 g_nextSync;
static u32 g_backoff;
static bool g_pmRetry;

static void syncSoon(u32 secs) { g_nextSync = now() + secs * SEC; }

static void refreshRunning(const char *why)
{
    FS_ProgramInfo info;
    u32 pid = 0;
    char tid[17];
    QueryResult q = queryApp(&info, &pid);
    g_pmRetry = q == QUERY_BUSY;
    if (q == QUERY_BUSY) return;

    if (g_run.active && (q == QUERY_NONE || pid != g_run.pid)) {
        u64 closed = g_run.tid;
        LightLock_Lock(&g_lock);
        g_run.active = false;
        playedLocked(closed);
        bumpEpoch();
        bool chosen = ssListContains(&g_games, closed);
        g_due |= chosen;
        LightLock_Unlock(&g_lock);
        ssFormatTid(closed, tid);
        logLine("CIERRA %s aviso=%s", tid, why);
        if (chosen) { g_backoff = 0; syncSoon(1); }
    }
    if (q == QUERY_RUNNING && !g_run.active) {
        bool card = info.mediaType == MEDIATYPE_GAME_CARD;
        LightLock_Lock(&g_lock);
        g_run.pid = pid;
        // A cartridge carries its own save: it isn't the same as the SD game's.
        g_run.tid = card ? 0 : info.programId;
        g_run.active = true;
        bumpEpoch();
        g_launchTid = 0;
        bool chosen = ssListContains(&g_games, g_run.tid);
        LightLock_Unlock(&g_lock);
        ssFormatTid(info.programId, tid);
        logLine("ABRE   %s [%s] aviso=%s libre BASE=%luK SYSTEM=%luK", tid,
                card ? "cartucho" : chosen ? "elegido" : "no elegido", why,
                osGetMemRegionFree(MEMREGION_BASE) / 1024, osGetMemRegionFree(MEMREGION_SYSTEM) / 1024);
    }
}

// ---- Worker ----

static void doSync(Op op, u64 only)
{
    bool pending = false;
    LightLock_Lock(&g_lock);
    if (op == OP_IDLE && (g_shut || g_sleep == SLEEP_ANSWERING)) { LightLock_Unlock(&g_lock); return; } // told to sleep just now
    g_op = op;
    g_opened = 0;
    g_answered = false;
    if (op == OP_APP) g_appAsked = false;
    LightLock_Unlock(&g_lock);
    // The app may come after another save manager within the same hbmenu, without any
    // application having been opened: what was known is not valid there, before or after.
    if (op == OP_APP) bumpEpoch();
    SsResult r = ssSync(only, &pending);
    if (op == OP_APP) bumpEpoch();
    static SsResult lastLogged = SS_OK;
    if (r != lastLogged) logLine("sincronizar: %s (wifi %u de 3)", ssResultText(r), osGetWifiStrength());
    lastLogged = r;
    // Not with a game open, whose Wi-Fi it is, nor with the lid closing, when there is no time.
    LightLock_Lock(&g_lock);
    bool calm = op == OP_IDLE && r == SS_OK && g_hook && !g_run.active && g_sleep != SLEEP_ASKED;
    LightLock_Unlock(&g_lock);
    if (calm) lumaWatch();
    newsPost(op != OP_APP); // they are already seeing it in the app
    if (op == OP_IDLE && r == SS_OK && g_hook && g_paired) newsHello(); // set up, and starting on its own
    reloadList(); // the list may come changed from the server
    LightLock_Lock(&g_lock);
    g_op = OP_NONE;
    g_lastResult = r;
    // With a Wi-Fi that leads nowhere it may not even fail: the game gets tired of waiting first.
    if (r == SS_ERR_NET || (op == OP_PRE && r == SS_CANCELLED && !g_answered && now() >= g_pre.deadline)) g_downUntil = now() + DOWN_MEMORY;
    if (!only) g_due = pending && (r == SS_ERR_NET || r == SS_OFFLINE || r == SS_CANCELLED);
    g_rounds++;
    bool stopped = op == OP_APP && g_stop;
    if (op == OP_APP) g_stop = false;
    LightLock_Unlock(&g_lock);
    if (!only || pending) {
        bool rejected = r != SS_OK && r != SS_ERR_NET && r != SS_OFFLINE && r != SS_CANCELLED;
        u32 max = rejected ? REJECTED_MAX : RETRY_MAX;
        if (!pending) g_backoff = 0;
        else if (rejected) g_backoff = g_backoff < REJECTED_MIN ? REJECTED_MIN : g_backoff * 4;
        else if (g_backoff == 0) g_backoff = RETRY_MIN;
        else if (g_backoff < RETRY_MAX) g_backoff *= 2;
        if (g_backoff > max) g_backoff = max;
        g_nextSync = now() + (pending ? g_backoff * SEC : IDLE_SYNC);
    }
    if (stopped) { g_due = false; g_backoff = 0; g_nextSync = now() + IDLE_SYNC; } // not again behind their back; it does go on when a game closes
}

// The save of the game being played. `urgent`: the lid is closing or has just been opened, so
// there is no waiting. `paused`: the game is stopped.
static void live(bool urgent, bool paused)
{
    static u32 pid, look, seen, told;
    static u64 next;
    static bool low;
    static const char *const text[] = {"igual", "subida", "se deja para el cierre", "estaba guardando", "no se puede leer", "no da tiempo"};
    u64 t = now();
    char id[17];
    LightLock_Lock(&g_lock);
    bool chosen = liveLocked();
    u64 tid = g_run.tid;
    LightLock_Unlock(&g_lock);
    if (!chosen) return;
    int battery = plBattery();
    bool dying = battery == 0 || battery == 1;
    if (pid != g_run.pid) { pid = g_run.pid; next = t + LIVE_FIRST; look = LIVE_LOOK; seen = 0; low = dying; }
    if (dying && !low) urgent = true; // the light has just started blinking: maybe there is no later
    low = dying;
    if (!urgent && t < next) return;
    if (!urgent && ssRate() && ssRate() < LIVE_SLOW_RATE) { // it would take long, and the game may need the Wi-Fi
        if (told != pid) logLine("jugando: la wifi va lenta (%lu KB/s), se sube al cerrar", ssRate() / 1024);
        told = pid;
        next = t + LIVE_LOOK * SEC;
        return;
    }

    u32 mark = plSaveMark(tid);
    if (mark && mark == seen) { // it hasn't saved since last time
        if (t >= next) next = t + LIVE_LOOK * SEC;
        return;
    }
    LightLock_Lock(&g_lock);
    g_op = OP_LIVE;
    LightLock_Unlock(&g_lock);
    SsLive what;
    if (paused) plNetHold();
    SsResult r = ssLive(tid, paused, &what);
    if (paused) plNetLetGo();
    newsPost(false);
    LightLock_Lock(&g_lock);
    g_op = OP_NONE;
    LightLock_Unlock(&g_lock);
    reloadList();
    bool done = r == SS_OK && what != LIVE_MOVING && what != LIVE_SLOW;
    if (done) seen = mark;
    if (what != LIVE_SAME || urgent) {
        ssFormatTid(tid, id);
        logLine("jugando %s: %s, %s %s (marca %s, bateria %d, %lu ms)", id, text[what], ssResultText(r), r == SS_ERR_NET ? netFailed() : "", mark ? "si" : "no", battery,
                (u32)((now() - t) / (SEC / 1000)));
    }
    t = now();
    if (r == SS_OK && what == LIVE_MOVING) next = t + LIVE_SETTLE;
    else if (done && what != LIVE_SAME) { next = t + LIVE_COOLDOWN; look = LIVE_LOOK; }
    else {
        next = t + look * SEC;
        // Without a mark, each look reads the whole save.
        if (!done || !mark) look = look * 2 > LIVE_LOOK_MAX ? LIVE_LOOK_MAX : look * 2;
    }
}

// A game has permission to open and hasn't shown up yet: it is no time to start anything.
static bool launching(void)
{
    LightLock_Lock(&g_lock);
    bool yes = g_launchTid && g_launchTid != SS_APP_TID && now() < g_launchUntil;
    LightLock_Unlock(&g_lock);
    return yes;
}

static void worker(void *arg)
{
    (void)arg;
    s64 val = 0, plugins = 0;
    srvSetBlockingPolicy(true); // it is per thread: if pm:dbg is full, retry later
    svcGetSystemInfo(&val, 0x10000, 0);
    svcGetSystemInfo(&plugins, 0x10000, 0x180); // as Rosalina asks for it; whether they were on when the console started
    bool hook = false;
    for (int i = 0; i < 5 && !hook; i++) { if (i) svcSleepThread(200 * 1000 * 1000LL); hook = hookPresent(); }
    g_hook = hook;
    reloadList();
    char about[64];
    about[readFile(SS_ABOUT_FILE, about, sizeof(about) - 1)] = '\0';
    logLine("---- iniciado, %s, Luma %lu.%lu.%lu, pm modificado: %s, plugins: %s, libre BASE=%luK SYSTEM=%luK", about[0] ? about : "Resume ?",
            (u32)val >> 24, ((u32)val >> 16) & 0xFF, ((u32)val >> 8) & 0xFF, hook ? "si" : "no", plugins & 1 ? "si" : "no",
            osGetMemRegionFree(MEMREGION_BASE) / 1024, osGetMemRegionFree(MEMREGION_SYSTEM) / 1024);
    refreshRunning("inicio");
    g_nextSync = g_quietUntil;
    u64 awakeAt = 0, awakeEnd = 0;

    while (!g_quit) {
        u64 t = now();
        s64 wait = 500 * 1000 * 1000LL;
        if (!g_pmRetry) {
            u64 left = g_nextSync > t ? g_nextSync - t : 0;
            if (g_run.active || launching()) left = 5 * SEC; // safety net in case an exit isn't notified
            if (awakeAt && awakeAt < t + left) left = awakeAt > t ? awakeAt - t : 0;
            if (g_shut) left = SHUT_LOOK;
            wait = (s64)(left / (SEC / 1000)) * 1000 * 1000;
            if (wait < 10 * 1000 * 1000LL) wait = 10 * 1000 * 1000LL;
        }
        LightLock_Lock(&g_lock);
        if (g_pre.state == PRE_ASKED || g_appAsked || g_reload || g_eventSeen || g_sleep == SLEEP_ASKED || g_awake) wait = 0;
        LightLock_Unlock(&g_lock);
        svcWaitSynchronization(g_wake, wait);
        if (g_quit) break;

        bool opened = g_shut && plLidOpen(); // the console doesn't always say that it has woken up
        LightLock_Lock(&g_lock);
        if (opened && g_shut) g_awake = true;
        bool pre = g_pre.state == PRE_ASKED, app = g_appAsked, reload = g_reload, event = g_eventSeen;
        bool asleep = g_sleep == SLEEP_ASKED, awake = g_awake;
        u32 id = g_eventId;
        u64 preTid = g_pre.tid;
        if (pre) g_pre.state = PRE_RUNNING;
        bool late = asleep && g_late;
        if (!asleep) g_late = false;
        if (awake || app || pre) g_shut = false;
        bool shut = g_shut;
        if (awake) g_downUntil = 0; // it may be somewhere else
        g_reload = g_eventSeen = g_awake = false; // doSync clears g_appAsked, so that the app doesn't see a gap
        LightLock_Unlock(&g_lock);

        if (awake) { awakeAt = now() + AWAKE_WAIT; awakeEnd = now() + AWAKE_GIVE_UP; logLine("tapa abierta"); }
        if (event || g_run.active || g_pmRetry) {
            char why[12] = "sondeo";
            if (event) sniprintf(why, sizeof(why), "0x%lX", id);
            refreshRunning(why);
        }
        if (pre) {
            doSync(OP_PRE, preTid);
            LightLock_Lock(&g_lock);
            if (g_pre.state == PRE_RUNNING) g_pre.state = PRE_DONE;
            LightLock_Unlock(&g_lock);
        }
        if (reload) { reloadList(); if (!app) { g_backoff = 0; syncSoon(3); } }
        if (app) doSync(OP_APP, 0);
        else if (!pre && asleep) {
            u64 began = now();
            if (late) {} // what was under way has just been cut off
            else if (g_run.active) live(true, true);
            else if (g_due) { plNetHold(); doSync(OP_IDLE, 0); plNetLetGo(); } // closed the game and then the lid
            u64 took = now() - began;
            // First the log: afterwards, the console is already going to sleep.
            logLine("tapa cerrada: %s %lu ms, tapa %s", g_sleep != SLEEP_ASKED ? "no ha dado tiempo en" : g_late ? "cortado a los" : "listo en", (u32)(took / (SEC / 1000)),
                    plLidOpen() ? "abierta" : "cerrada");
            sleepAnswer();
        }
        // With a game open nothing gets started: the Wi-Fi is all its own.
        else if (shut) {}
        else if (!pre && !g_run.active && !launching() && now() >= g_nextSync) doSync(OP_IDLE, 0);
        else if (!pre && awakeAt && now() >= awakeAt) {
            // Also with a game open, once: the other games get up to date, and its own save goes up
            // if there was no time to do it on closing the lid.
            doSync(OP_IDLE, 0);
            bool offline = g_lastResult == SS_OFFLINE || g_lastResult == SS_ERR_NET;
            awakeAt = offline && now() < awakeEnd ? now() + (g_lastResult == SS_OFFLINE ? AWAKE_OFFLINE : AWAKE_RETRY) : 0;
            if (!offline && g_sleep != SLEEP_ASKED) live(true, false); // if it has been closed again, it is done the other way
        } else if (!pre && g_run.active) live(false, false);
    }
    logLine("---- detenido");
}

// ---- Port ----

// Returns 1 if the game has to wait. pm asks again every 100 ms.
static u32 prelaunch(u64 tid)
{
    u32 wait = 0;
    LightLock_Lock(&g_lock);
    u64 t = now();
    bool fresh = g_pre.state == PRE_NONE || g_pre.tid != tid || t - g_pre.lastAsk > 5 * SEC;
    if (fresh) {
        bool sync = g_unfinished || (g_paired && t >= g_downUntil && ssListContains(&g_games, tid));
        g_pre.tid = tid;
        g_pre.start = t;
        g_pre.deadline = t + (g_unfinished ? PRE_BUDGET : PRE_FIRST);
        g_pre.state = sync ? PRE_ASKED : PRE_DONE;
        if (sync) svcSignalEvent(g_wake);
    }
    g_pre.lastAsk = t;
    if (g_busyTid == tid) wait = 1; // it is being read or written: always wait
    else if (g_pre.state != PRE_DONE && t < g_pre.deadline) wait = 1;
    if (!wait) {
        g_pre.state = PRE_NONE;
        g_launchTid = tid;
        g_launchUntil = t + LAUNCH_WINDOW;
        // What is going up or coming down is only left to finish if it is about to.
        if (g_op == OP_IDLE && tid != SS_APP_TID) g_opened = ssSendLeft() > PLAY_GRACE / SEC ? t : t + PLAY_GRACE;
    }
    LightLock_Unlock(&g_lock);
    return wait;
}

static void handleCommand(bool *isApp)
{
    u32 *cmd = getThreadCommandBuffer();
    u32 id = cmd[0] >> 16;
    switch (id) {
    case SS_CMD_PRELAUNCH: {
        u32 wait = prelaunch(cmd[1] | (u64)cmd[2] << 32);
        cmd[2] = wait;
        cmd[0] = IPC_MakeHeader(id, 2, 0);
        break;
    }
    case SS_CMD_APPSYNC:
    case SS_CMD_RELOAD:
        LightLock_Lock(&g_lock);
        if (id == SS_CMD_RELOAD) g_reload = true;
        else {
            g_appAsked = true;
            if (!*isApp) { *isApp = true; g_appSessions++; }
        }
        LightLock_Unlock(&g_lock);
        svcSignalEvent(g_wake);
        cmd[0] = IPC_MakeHeader(id, 1, 0);
        break;
    case SS_CMD_STOP:
        LightLock_Lock(&g_lock);
        g_stop = g_appAsked || g_op == OP_APP;
        LightLock_Unlock(&g_lock);
        cmd[0] = IPC_MakeHeader(id, 1, 0);
        break;
    case SS_CMD_PROGRESS:
        cmd[2] = g_ssNow.fin;
        cmd[3] = g_ssNow.tid;
        cmd[4] = g_ssNow.doing;
        cmd[5] = g_ssMoved;
        cmd[6] = g_ssNow.size;
        for (u32 i = 0; i < 8; i++) { cmd[7 + 2 * i] = g_ssNow.last[i].tid; cmd[8 + 2 * i] = g_ssNow.last[i].status; }
        cmd[0] = IPC_MakeHeader(id, 22, 0);
        break;
    case SS_CMD_STATUS:
        LightLock_Lock(&g_lock);
        cmd[2] = g_op != OP_NONE || g_appAsked;
        cmd[3] = g_rounds;
        cmd[4] = g_lastResult;
        cmd[5] = g_hook;
        LightLock_Unlock(&g_lock);
        cmd[0] = IPC_MakeHeader(id, 5, 0);
        break;
    default:
        cmd[0] = IPC_MakeHeader(0, 1, 0);
        cmd[1] = 0xD900182F;
        return;
    }
    cmd[1] = 0;
}

#define MAX_SESSIONS 4
#define FIXED 3 // notifications, port and timer

static void serve(Handle sem, Handle port)
{
    Handle h[FIXED + MAX_SESSIONS] = {sem, port, g_timer};
    bool isApp[FIXED + MAX_SESSIONS] = {false};
    s32 n = FIXED;
    Handle reply = 0;
    while (!g_quit) {
        s32 i = -1;
        if (!reply) getThreadCommandBuffer()[0] = 0xFFFF0000;
        Result res = svcReplyAndReceive(&i, h, n, reply);
        if (R_FAILED(res)) {
            if ((u32)res != 0xC920181A) return; // session closed by the other side
            if (i < 0) for (i = FIXED; i < n && h[i] != reply; i++);
            reply = 0;
            if (i < FIXED || i >= n) return;
            svcCloseHandle(h[i]);
            if (isApp[i]) { LightLock_Lock(&g_lock); g_appSessions--; LightLock_Unlock(&g_lock); }
            n--;
            h[i] = h[n];
            isApp[i] = isApp[n];
            continue;
        }
        reply = 0;
        if (i == 0) {
            u32 id = 0;
            if (R_FAILED(srvReceiveNotification(&id))) continue;
            if (id == NOTIF_TERMINATE) return;
            if (id == NOTIF_SLEEP) sleepAsked();
            else if (id != NOTIF_AWAKE) bumpEpoch();
            LightLock_Lock(&g_lock);
            if (id == NOTIF_AWAKE) g_awake = true;
            else if (id != NOTIF_SLEEP) { g_eventSeen = true; g_eventId = id; }
            LightLock_Unlock(&g_lock);
            svcSignalEvent(g_wake);
        } else if (i == 1) {
            Handle s;
            if (R_FAILED(svcAcceptSession(&s, port))) continue;
            if (n == FIXED + MAX_SESSIONS) { svcCloseHandle(s); continue; }
            h[n] = s;
            isApp[n++] = false;
        } else if (i == 2) sleepTick();
        else {
            handleCommand(&isApp[i]);
            reply = h[i];
        }
    }
}

int main(void)
{
    Handle sem, port, client;
    LightLock_Init(&g_lock);
    g_quietUntil = now() + BOOT_QUIET;
    if (R_FAILED(svcCreateEvent(&g_wake, RESET_ONESHOT)) || R_FAILED(srvEnableNotification(&sem))) return 0;

    srvSetBlockingPolicy(true); // this thread must never get stuck waiting for a service
    g_canSleep = R_SUCCEEDED(svcCreateTimer(&g_timer, RESET_ONESHOT));
    if (!g_canSleep && R_FAILED(svcCreateEvent(&g_timer, RESET_ONESHOT))) return 0; // one that never fires

    // At boot the SD card may not be mounted yet.
    Result res = -1;
    for (int i = 0; i < 20 && R_FAILED(res); i++) {
        if (i > 0) svcSleepThread(500 * 1000 * 1000LL);
        res = FSUSER_OpenArchive(&g_sd, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""));
    }
    if (R_FAILED(res)) return 0;
    if (fileExists(SS_DISABLE_FILE)) goto end;
    static const char *const dirs[] = {"/3ds", SS_DIR, SS_STATE_DIR, SS_REQ_DIR, SS_BACKUP_DIR, SS_TMP_DIR};
    for (u32 i = 0; i < sizeof(dirs) / sizeof(*dirs); i++) FSUSER_CreateDirectory(g_sd, sdPath(dirs[i]), 0);
    reloadList();

    if (R_FAILED(svcCreatePort(&port, &client, SS_PORT, MAX_SESSIONS))) goto end;
    svcCloseHandle(client);
    // sm allows 17 subscriptions per process: exactly these and the two in watchSleep. Two of the
    // sixteen ways of closing are left out; if one ever comes, the worker sees it within 5 s.
    srvSubscribe(NOTIF_APP_START);
    for (u32 i = 0; i < NOTIF_APP_ENDS; i++) srvSubscribe(NOTIF_APP_END + i);

    // Lower priority than this thread (50), so that notifications always come first.
    Thread th = threadCreate(worker, NULL, WORKER_STACK, 0x3A, -2, false);
    if (!th) logLine("---- sin memoria para trabajar: el modulo se cierra");
    else {
        serve(sem, port);
        g_quit = true;
        svcSignalEvent(g_wake);
        // If it is busy with a save, let it finish. If it is only using the network (looking up
        // a name can't be cancelled), the shutdown isn't delayed for that.
        bool ended = false;
        for (int i = 0; i < 100 && !(ended = R_SUCCEEDED(threadJoin(th, 100 * 1000 * 1000LL))); i++) {
            LightLock_Lock(&g_lock);
            bool busy = g_busyTid != 0;
            LightLock_Unlock(&g_lock);
            if (!busy && i >= 5) break;
        }
        if (!ended) plLight(PL_LIGHT_OFF); // it won't get to do it
    }
    watchSleep(false);
    sleepAnswer();
    svcCloseHandle(port);
end:
    FSUSER_CloseArchive(g_sd);
    return 0;
}
