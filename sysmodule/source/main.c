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
// The exception is SS_LIVE (off; `make LIVE=1`): the save of the open game is read, never
// written, to upload it as soon as the game saves. Being tried out on consoles.

#include <3ds.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "engine.h"
#include "gate.h"
#include "plat.h"

#define NOTIF_TERMINATE  0x100u
#define NOTIF_APP_START  0x10Cu
#define NOTIF_APP_END    0x110u // 0x110-0x11F depending on how the game was launched
#define LOG_MAX_BYTES    (256 * 1024)
#define SEC              ((u64)SYSCLOCK_ARM11)
#define PRE_FIRST        (5 * SEC)   // how long a game waits for the server to answer
#define PRE_BUDGET       (15 * SEC)  // and, if it has answered, for the save to download
#define DOWN_MEMORY      (120 * SEC) // if it wasn't answering less than this ago, don't even try
#define LAUNCH_WINDOW    (60 * SEC)  // a game with permission may take a while to show up
#define BOOT_QUIET       (20 * SEC)  // at boot one may already be opening
#define IDLE_SYNC        (600 * SEC)
#define RETRY_MIN        15
#define RETRY_MAX        300
#ifndef SS_LIVE
#define SS_LIVE 0
#endif
#define LIVE_POLL        (2 * SEC)
#define LIVE_FIRST       (30 * SEC)  // don't get in the way while the game loads
#define LIVE_SETTLE      (4 * SEC)   // without changes, to call a save finished
#define LIVE_BLIND       (60 * SEC)  // read it now and then even if its date hasn't changed: does the date work?
#define LIVE_RETRY       (30 * SEC)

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
static u32 g_rounds, g_lastResult;
static u64 g_quietUntil;
static u64 g_downUntil;                                  // the server wasn't answering just now
static u32 g_epoch;                                      // see plAppEpoch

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
    else if (g_op == OP_IDLE) ok = ok && now() >= g_quietUntil;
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
    bool yes = g_quit || (g_op == OP_PRE ? preExpired() : g_pre.state == PRE_ASKED);
    LightLock_Unlock(&g_lock);
    return yes;
}

void gateServerAlive(void)
{
    LightLock_Lock(&g_lock);
    if (g_pre.state == PRE_RUNNING) g_pre.deadline = g_pre.start + PRE_BUDGET;
    g_downUntil = 0;
    LightLock_Unlock(&g_lock);
}

u32 gateEpoch(void) { return __atomic_load_n(&g_epoch, __ATOMIC_SEQ_CST); }
static void bumpEpoch(void) { __atomic_add_fetch(&g_epoch, 1, __ATOMIC_SEQ_CST); }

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
    u32 secs = (u32)((osGetTime() / 1000) % 86400);
    int n = sniprintf(line, sizeof(line), "%02lu:%02lu:%02lu ", secs / 3600, secs / 60 % 60, secs % 60);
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
    bool unfinished = fileExists(SS_JOURNAL_FILE);
    LightLock_Lock(&g_lock);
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
        bumpEpoch();
        bool chosen = ssListContains(&g_games, closed);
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
    g_op = op;
    if (op == OP_APP) g_appAsked = false;
    LightLock_Unlock(&g_lock);
    // The app may come after another save manager within the same hbmenu, without any
    // application having been opened: what was known is not valid there, before or after.
    if (op == OP_APP) bumpEpoch();
    SsResult r = ssSync(only, &pending);
    if (op == OP_APP) bumpEpoch();
    static SsResult lastLogged = SS_OK;
    if (r != lastLogged) logLine("sincronizar: %s", ssResultText(r));
    lastLogged = r;
    newsPost(op != OP_APP); // they are already seeing it in the app
    reloadList(); // the list may come changed from the server
    LightLock_Lock(&g_lock);
    g_op = OP_NONE;
    g_lastResult = r;
    if (r == SS_ERR_NET) g_downUntil = now() + DOWN_MEMORY;
    g_rounds++;
    LightLock_Unlock(&g_lock);
    if (!only || pending) {
        if (!pending) g_backoff = 0;
        else if (g_backoff == 0) g_backoff = RETRY_MIN;
        else if (g_backoff < RETRY_MAX) g_backoff *= 2;
        g_nextSync = pending ? now() + (g_backoff > RETRY_MAX ? RETRY_MAX : g_backoff) * SEC : now() + IDLE_SYNC;
    }
}

// The save of the game being played. Called every LIVE_POLL.
static void live(void)
{
    static u32 pid, date;
    static u64 due, blind;
    static int battery = -1;
    static const char *const text[] = {"igual", "SUBIDA", "se deja para el cierre", "estaba guardando", "NO SE PUEDE LEER"};
    u64 tid = g_run.tid, t = now();
    char id[17];
    LightLock_Lock(&g_lock);
    bool chosen = g_run.active && tid && g_paired && ssListContains(&g_games, tid);
    LightLock_Unlock(&g_lock);
    if (!chosen) return;
    ssFormatTid(tid, id);
    u32 d = plSaveTime(tid);
    if (pid != g_run.pid) { pid = g_run.pid; date = d; due = 0; blind = t + LIVE_FIRST; battery = -1; }
    int b = plBattery();
    if (b != battery) { logLine("EN JUEGO bateria %d", b); battery = b; }
    if (d != date) { logLine("EN JUEGO %s: cambia la fecha de la partida", id); date = d; due = t + LIVE_SETTLE; }
    bool byDate = due && t >= due;
    if (!byDate && t < blind) return;

    LightLock_Lock(&g_lock);
    g_op = OP_LIVE;
    LightLock_Unlock(&g_lock);
    SsLive what;
    g_readMs = 0;
    SsResult r = ssLive(tid, &what);
    newsPost(false);
    LightLock_Lock(&g_lock);
    g_op = OP_NONE;
    LightLock_Unlock(&g_lock);
    reloadList();
    logLine("EN JUEGO %s: %s (por %s; leer %lu ms, todo %lu ms; %s)", id, text[what], byDate ? "fecha" : "tiempo", g_readMs,
            (u32)((now() - t) / (SEC / 1000)), ssResultText(r));
    blind = now() + LIVE_BLIND;
    // Still to be uploaded: soon again. (If it can't be read, trying every minute is enough.)
    due = what == LIVE_MOVING ? now() + LIVE_SETTLE : r != SS_OK && what != LIVE_UNREADABLE ? now() + LIVE_RETRY : 0;
}

static void worker(void *arg)
{
    (void)arg;
    s64 val = 0;
    srvSetBlockingPolicy(true); // it is per thread: if pm:dbg is full, retry later
    svcGetSystemInfo(&val, 0x10000, 0);
    bool hook = false;
    for (int i = 0; i < 5 && !hook; i++) { if (i) svcSleepThread(200 * 1000 * 1000LL); hook = hookPresent(); }
    g_hook = hook;
    reloadList();
    logLine("---- iniciado, Luma %lu.%lu.%lu, pm modificado: %s, libre BASE=%luK SYSTEM=%luK",
            (u32)val >> 24, ((u32)val >> 16) & 0xFF, ((u32)val >> 8) & 0xFF, hook ? "si" : "no",
            osGetMemRegionFree(MEMREGION_BASE) / 1024, osGetMemRegionFree(MEMREGION_SYSTEM) / 1024);
    refreshRunning("inicio");
    g_nextSync = g_quietUntil;

    while (!g_quit) {
        u64 t = now();
        s64 wait = 500 * 1000 * 1000LL;
        if (!g_pmRetry) {
            u64 left = g_nextSync > t ? g_nextSync - t : 0;
            if (g_run.active) left = SS_LIVE ? LIVE_POLL : 5 * SEC; // safety net in case an exit isn't notified
            wait = (s64)(left / (SEC / 1000)) * 1000 * 1000;
            if (wait < 10 * 1000 * 1000LL) wait = 10 * 1000 * 1000LL;
        }
        LightLock_Lock(&g_lock);
        if (g_pre.state == PRE_ASKED || g_appAsked || g_reload || g_eventSeen) wait = 0;
        LightLock_Unlock(&g_lock);
        svcWaitSynchronization(g_wake, wait);
        if (g_quit) break;

        LightLock_Lock(&g_lock);
        bool pre = g_pre.state == PRE_ASKED, app = g_appAsked, reload = g_reload, event = g_eventSeen;
        u32 id = g_eventId;
        u64 preTid = g_pre.tid;
        if (pre) g_pre.state = PRE_RUNNING;
        g_reload = g_eventSeen = false; // doSync clears g_appAsked, so that the app doesn't see a gap
        LightLock_Unlock(&g_lock);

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
        // With a game open nothing gets started: the Wi-Fi is all its own.
        else if (!pre && !g_run.active && now() >= g_nextSync) doSync(OP_IDLE, 0);
        else if (SS_LIVE && !pre && g_run.active) live();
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

static void serve(Handle sem, Handle port)
{
    Handle h[2 + MAX_SESSIONS] = {sem, port};
    bool isApp[2 + MAX_SESSIONS] = {false};
    s32 n = 2;
    Handle reply = 0;
    while (!g_quit) {
        s32 i = -1;
        if (!reply) getThreadCommandBuffer()[0] = 0xFFFF0000;
        Result res = svcReplyAndReceive(&i, h, n, reply);
        if (R_FAILED(res)) {
            if ((u32)res != 0xC920181A) return; // session closed by the other side
            if (i < 0) for (i = 2; i < n && h[i] != reply; i++);
            reply = 0;
            if (i < 2 || i >= n) return;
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
            bumpEpoch();
            LightLock_Lock(&g_lock);
            g_eventSeen = true;
            g_eventId = id;
            LightLock_Unlock(&g_lock);
            svcSignalEvent(g_wake);
        } else if (i == 1) {
            Handle s;
            if (R_FAILED(svcAcceptSession(&s, port))) continue;
            if (n == 2 + MAX_SESSIONS) { svcCloseHandle(s); continue; }
            h[n] = s;
            isApp[n++] = false;
        } else {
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
    // sm allows 17 subscriptions per process: exactly these.
    srvSubscribe(NOTIF_APP_START);
    for (u32 i = 0; i < 16; i++) srvSubscribe(NOTIF_APP_END + i);

    // Lower priority than this thread (50), so that notifications always come first.
    Thread th = threadCreate(worker, NULL, WORKER_STACK, 0x3A, -2, false);
    if (!th) logLine("---- sin memoria para trabajar: el modulo se cierra");
    else {
        serve(sem, port);
        g_quit = true;
        svcSignalEvent(g_wake);
        // If it is busy with a save, let it finish. If it is only using the network (looking up
        // a name can't be cancelled), the shutdown isn't delayed for that.
        for (int i = 0; i < 100 && R_FAILED(threadJoin(th, 100 * 1000 * 1000LL)); i++) {
            LightLock_Lock(&g_lock);
            bool busy = g_busyTid != 0;
            LightLock_Unlock(&g_lock);
            if (!busy && i >= 5) break;
        }
    }
    svcCloseHandle(port);
end:
    FSUSER_CloseArchive(g_sd);
    return 0;
}
