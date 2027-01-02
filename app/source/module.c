#include "module.h"
#include <dirent.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "games.h"
#include "tz.h"
#include "lang.h"
#include "luma.h"
#include "luma_versions.h"

#define PM_PRODUCT_PREFIX "SAVESYNC-PM"
#define STUCK_MS 20000 // no news from the module

bool g_running, g_autoOn;
static __thread char *s_msg; // per thread: starting the module has its own
static __thread size_t s_cap;

extern Result lumaControlService(u32 op, Handle *out, const char *name); // Luma's svc 0xB0

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s_msg, s_cap, fmt, ap);
    va_end(ap);
}

static u8 *readAll(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    u8 *b = n > 0 ? malloc(n) : NULL;
    if (b && fread(b, 1, n, f) != (size_t)n) { free(b); b = NULL; }
    fclose(f);
    *len = b ? (size_t)n : 0;
    return b;
}

// 1 = copied, 0 = was already the same, -1 = error
static int installFile(const char *from, const char *to)
{
    size_t a, b;
    u8 *src = readAll(from, &a), *cur = readAll(to, &b);
    int r = -1;
    if (src) {
        if (cur && a == b && memcmp(src, cur, a) == 0) r = 0;
        else r = writeAtomic(to, src, a) ? 1 : -1;
    }
    free(src);
    free(cur);
    return r;
}

bool moduleRunning(void)
{
    u32 pids[64];
    s32 n = 0;
    if (R_FAILED(svcGetProcessList(&n, pids, 64))) return false;
    for (s32 i = 0; i < n && i < 64; i++) {
        Handle p;
        s64 tid = 0;
        if (R_FAILED(svcOpenProcess(&p, pids[i]))) continue;
        Result res = svcGetProcessInfo(&tid, p, 0x10001); // Luma extension: Title ID
        svcCloseHandle(p);
        if (R_SUCCEEDED(res) && (u64)tid == SS_MODULE_TID) return true;
    }
    return false;
}

static u32 lumaVersion(void)
{
    s64 raw = 0;
#ifdef SS_EMU // there is no Luma there: it is written by hand, to see the screens
    unsigned v[3] = {0};
    FILE *f = fopen(SD("/luma/version.txt"), "r");
    if (f) { if (fscanf(f, "%u.%u.%u", v, v + 1, v + 2) == 3) raw = LUMA_VERSION(v[0], v[1], v[2]); fclose(f); }
#else
    if (R_FAILED(svcGetSystemInfo(&raw, 0x10000, 0))) return 0;
#endif
    return (u32)raw & ~0xFFu;
}

// Looked at once and remembered: the settings ask on every frame, and the answer is on the SD card.
static struct { bool known; u32 now, last; const char *pm; } s_luma;
static void readLuma(void)
{
    u32 v = s_luma.now = lumaVersion();
    s_luma.known = true;
    s_luma.last = lumaLast();
    s_luma.pm = NULL;
#define X(id, first, last, file) if ((v >= (first) && v <= (last)) || (id == LUMA_NEWEST_PM && lumaApproved(v))) s_luma.pm = file;
    LUMA_PMS(X)
#undef X
}

// The pm that matches the running Luma; NULL if there is none.
static const char *pmForLuma(void)
{
    if (!s_luma.known) readLuma();
    return s_luma.pm;
}

LumaFit lumaFit(char text[16], char last[16])
{
    bool fits = pmForLuma() != NULL;
    lumaText(s_luma.now, text);
    lumaText(s_luma.last, last);
    return !s_luma.now ? LUMA_NONE : fits ? LUMA_FITS : s_luma.now < LUMA_OLDEST ? LUMA_OLD : LUMA_NEW;
}

SsResult lumaCheckThis(bool *same, int *status) { return lumaAsk(lumaVersion(), same, status); }

bool lumaAccept(void)
{
    bool ok = lumaApprove(lumaVersion());
    readLuma();
    return ok;
}

// 0 = none, 1 = ours, 2 = from another project
static int installedPm(void)
{
    char code[16] = {0};
    FILE *f = fopen(SD(SS_PM_CXI), "rb");
    if (!f) return 0;
    fseek(f, 0x150, SEEK_SET); // product code in the NCCH header
    size_t n = fread(code, 1, sizeof(code), f);
    fclose(f);
    return n == sizeof(code) && memcmp(code, PM_PRODUCT_PREFIX, strlen(PM_PRODUCT_PREFIX)) == 0 ? 1 : 2;
}

// Brings our pm up to date, if it is in place. 1 if it changed.
static int updatePm(void)
{
    const char *pm = installedPm() == 1 ? pmForLuma() : NULL;
    return pm ? installFile(pm, SD(SS_PM_CXI)) : 0;
}

// What our pm needs when Luma changes (luma-pm/resume.c): all of the pms, to put the right one in place, and whether it
// can open Resume, which is only in the HOME Menu if the .cia is installed.
static void helpPm(bool on)
{
    u64 id = SS_APP_TID;
    AM_TitleEntry e;
#define X(n, first, last, file) if (on) installFile(file, SD(LUMA_PM_SPARE(n))); else remove(SD(LUMA_PM_SPARE(n)));
    LUMA_PMS(X)
#undef X
    if (on && R_SUCCEEDED(AM_GetTitleInfo(MEDIATYPE_SD, 1, &id, &e))) writeAtomic(SD(LUMA_OPEN_FILE), "1", 1);
    else remove(SD(LUMA_OPEN_FILE));
}

bool pmAway(void) { return installedPm() == 0 && access(SD(LUMA_PM_AWAY), F_OK) == 0; }

// Luma changed and our pm stepped aside (luma-pm/resume.c). If there is one for the new Luma, autostart goes
// back to how it was. 1 if so.
static int bringPmBack(void)
{
    const char *pm = pmAway() ? pmForLuma() : NULL;
    if (!pm || installFile(pm, SD(SS_PM_CXI)) < 0) return 0;
    remove(SD(LUMA_PM_AWAY));
    return 1;
}

void moduleRefresh(void)
{
    g_running = moduleRunning();
    readLuma(); // the module may have found a new one
    g_autoOn = installedPm() == 1;
}

static bool lumaReady(void)
{
    s64 v = 0;
    if (R_FAILED(svcGetSystemInfo(&v, 0x10000, 0)) || v == 0) {
        say(T("No se detecta Luma3DS."));
        return false;
    }
    svcGetSystemInfo(&v, 0x10000, 0x203);
    if (v == 0) {
        say(T("Luma arrancó desde la NAND y no usará la carpeta /luma de la SD."));
        return false;
    }
    svcGetSystemInfo(&v, 0x10000, 3);
    if (!(v & BIT(1))) { // LOADEXTFIRMSANDMODULES
        say(T("Activa \"Enable loading external FIRMs and modules\" en Luma "
                 "(mantén SELECT al encender)."));
        return false;
    }
    return true;
}

static Result launch(u64 tid)
{
    Handle pm = 0;
    Result res = lumaControlService(0, &pm, "pm:app");
    if (R_FAILED(res)) return res;
    FS_ProgramInfo info = {.programId = tid, .mediaType = MEDIATYPE_NAND};
    u32 *cmd = getThreadCommandBuffer();
    cmd[0] = IPC_MakeHeader(1, 5, 0); // PMAPP:LaunchTitle
    memcpy(cmd + 1, &info, sizeof(info));
    cmd[5] = PMLAUNCHFLAG_LOAD_DEPENDENCIES;
    res = svcSendSyncRequest(pm);
    if (R_SUCCEEDED(res)) res = (Result)cmd[1];
    svcCloseHandle(pm);
    return res;
}

int clockCity(void)
{
    size_t n;
    char zone[48] = "";
    u8 *b = readAll(SD(SS_CLOCK_FILE), &n);
    if (b && n < sizeof(zone)) memcpy(zone, b, n);
    free(b);
    zone[strcspn(zone, "\r\n")] = '\0';
    return tzFind(zone);
}

bool clockSet(int city, char *msg, size_t cap)
{
    s_msg = msg;
    s_cap = cap;
    if (city < 0) {
        remove(SD(SS_CLOCK_CXI));
        bool ok = remove(SD(SS_CLOCK_FILE)) == 0;
        say(ok ? T("La consola ya no cambia la hora: se queda la que pongas. Las fechas de tus partidas serán correctas igual.") : T("No se pudo borrar de la SD."));
        return ok;
    }
    if (installFile("romfs:/clock.cxi", SD(SS_CLOCK_CXI)) < 0 ||
        !writeAtomic(SD(SS_CLOCK_FILE), tzCities[city].zone, strlen(tzCities[city].zone))) {
        say(T("No se pudo copiar a la SD."));
        return false;
    }
    say(g_autoOn ? T("Hora de %s. Se ajustará al encender la consola.") :
        T("Hora de %s. Para que se ajuste al encender, activa el arranque automático."), tzCities[city].name);
    return true;
}

bool clockNow(char *msg, size_t cap)
{
    s_msg = msg;
    s_cap = cap;
    if (!lumaReady()) return false;
    remove(SD(SS_CLOCK_LAST));
    if (!writeAtomic(SD(SS_CLOCK_NOW), "1", 1)) { say(T("No se pudo escribir en la SD.")); return false; }
    Result res = launch(SS_CLOCK_TID);
    if (R_FAILED(res)) { remove(SD(SS_CLOCK_NOW)); say(T("No arrancó: error 0x%08lX"), (u32)res); }
    return R_SUCCEEDED(res);
}

bool clockLast(u32 *when, s32 *off, bool *ok)
{
    size_t n;
    char t[64] = "";
    unsigned long w, res;
    long o;
    u8 *b = readAll(SD(SS_CLOCK_LAST), &n);
    if (b && n < sizeof(t)) memcpy(t, b, n);
    free(b);
    if (sscanf(t, "%lu %ld %lx", &w, &o, &res) != 3) return false;
    *when = w;
    *off = o;
    *ok = R_SUCCEEDED((Result)res);
    return true;
}

bool moduleStart(char *msg, size_t cap)
{
    s_msg = msg;
    s_cap = cap;
    if (!lumaReady()) return false;
    int r = installFile("romfs:/savesync.cxi", SD(SS_MODULE_CXI));
    if (r < 0) { say(T("No se pudo copiar el módulo a la SD.")); return false; }
    updatePm();
    if (moduleRunning()) {
        say(r ? T("Módulo actualizado: reinicia para usarlo.") : T("Ya estaba funcionando."));
        return true;
    }
    Result res = launch(SS_MODULE_TID);
    if (R_FAILED(res)) say(T("No arrancó: error 0x%08lX"), (u32)res);
    else say(T("Módulo arrancado."));
    return R_SUCCEEDED(res);
}

// ---- Talking to the module ----

typedef struct {
    ModReply reply;
    volatile u32 beats;          // goes up with each step: if it stops, something is not answering
    volatile bool over, leave;
    const char *volatile step;
    volatile bool stop, tells;   // it has been cancelled; `now` is valid
    LightLock lock;              // of `now`
    ModNow now;
    u32 seen;                    // driven by modulePoll
    u64 seenAt;
} Run;
static Run *s_run;

// The steps are kept on the SD card: if the whole console freezes, they show where.
static void step(Run *r, const char *what)
{
    FILE *f = fopen(SD(SS_DIR "/modulo.txt"), r->beats ? "a" : "w");
    r->step = what;
    r->beats++;
    if (!f) return;
    fprintf(f, "%lu %s\n", localNow(), what);
    fclose(f);
}

static bool callFor(Handle port, u32 id, u32 *out, u32 words)
{
    u32 *cmd = getThreadCommandBuffer();
    cmd[0] = IPC_MakeHeader(id, 0, 0);
    if (R_FAILED(svcSendSyncRequest(port)) || R_FAILED((Result)cmd[1])) return false;
    if (out) memcpy(out, cmd, words * sizeof(u32));
    return true;
}
static bool call(Handle port, u32 id, u32 out[6]) { return callFor(port, id, out, 6); }

static void lookNow(Run *r, Handle port, bool first)
{
    u32 w[23];
    if ((!first && !r->tells) || !callFor(port, SS_CMD_PROGRESS, w, 23)) return;
    LightLock_Lock(&r->lock);
    memcpy(&r->now, w + 2, offsetof(ModNow, base));
    if (first) r->now.base = r->now.fin;
    LightLock_Unlock(&r->lock);
    r->tells = true;
}

#ifdef SS_EMU // there is no module there: with pass.txt, a made-up pass at that many KB/s, to see the screens
static bool s_fake;
static u32 fakeSpeed(void)
{
    unsigned v = 0;
    FILE *f = fopen(SD("/pass.txt"), "r");
    if (f) { if (fscanf(f, "%u", &v) != 1) v = 0; fclose(f); }
    return v;
}
static int cmpId(const void *a, const void *b) { u64 x = *(const u64 *)a, y = *(const u64 *)b; return x < y ? -1 : x > y; }
static void fakePass(Run *r)
{
    static u64 ids[300];
    u32 n = 0, speed = fakeSpeed() * 1024;
    for (u32 i = 0; i < g_count && n < 300; i++) if (gamesChosen(&g_titles[i]) && g_titles[i].st.status != ST_OK) ids[n++] = g_titles[i].id;
    qsort(ids, n, sizeof(*ids), cmpId);
    r->tells = true;
    for (u32 i = 0; i < n && !r->stop; i++) {
        if (i % 4 == 1 || (n > 30 && i < 20)) continue; // up to date: the real one says nothing of these
        r->now.size = r->now.moved = 0;
        r->now.doing = DOING_LOOK;
        r->now.tid = (u32)ids[i];
        svcSleepThread(400 * 1000 * 1000LL);
        r->now.size = (30 + (u32)(ids[i] >> 8) * 37 % 500) * 1024;
        r->now.doing = i % 5 == 3 ? DOING_DOWN : DOING_UP;
        while (r->now.moved < r->now.size && !r->stop) { svcSleepThread(100 * 1000 * 1000LL); r->now.moved += speed / 10; r->beats++; }
        r->now.last[i % 8].tid = (u32)ids[i];
        r->now.last[i % 8].status = r->stop ? ST_UPLOAD : i == 2 ? ST_CONFLICT : i == 5 ? ST_ERROR : ST_OK;
        r->now.fin++;
        r->now.tid = 0;
    }
    r->reply.ok = true;
    r->reply.result = r->stop ? SS_CANCELLED : SS_OK;
}
#endif

static void talk(Run *r)
{
#ifdef SS_EMU
    if (s_fake && r->reply.sync) { fakePass(r); return; }
#endif
    ModReply *m = &r->reply;
    Handle port = 0;
    u32 st[6], rounds;
    bool told = false;
    s_msg = m->msg;
    s_cap = sizeof(m->msg);
    step(r, N("comprobar si funciona"));
    if (!moduleRunning()) {
        step(r, N("arrancar"));
        if (!moduleStart(m->msg, sizeof(m->msg))) return;
    } else say(T("Ya estaba funcionando."));
    step(r, N("conectar"));
    for (int i = 0; i < 80 && R_FAILED(svcConnectToPort(&port, SS_PORT)); i++) { // it takes a moment after starting
        port = 0;
        r->beats++;
        svcSleepThread(100 * 1000 * 1000LL);
    }
    if (!port) { say(T("El módulo arranca, pero se cierra. Revisa /3ds/SaveSync/log.txt.")); return; }
    step(r, N("preguntar"));
    m->ok = call(port, SS_CMD_STATUS, st);
    if (m->ok && m->sync) {
        rounds = st[3];
        step(r, N("pedir la vuelta"));
        lookNow(r, port, true);
        m->ok = call(port, SS_CMD_APPSYNC, NULL);
        step(r, N("sincronizar"));
        while (m->ok && !r->leave) { // while the session stays open, it can write saves
            svcSleepThread(200 * 1000 * 1000LL);
            if (r->stop && !told) told = call(port, SS_CMD_STOP, NULL);
            lookNow(r, port, false);
            m->ok = call(port, SS_CMD_STATUS, st);
            r->beats++;
            if (m->ok && !st[2] && st[3] != rounds) break;
        }
        m->result = (SsResult)st[4];
    }
    svcCloseHandle(port);
    if (!m->ok) say(T("El módulo se ha cerrado. Revisa /3ds/SaveSync/log.txt."));
    step(r, m->ok ? N("hecho") : N("se ha cerrado"));
}

static void runThread(void *arg)
{
    Run *r = arg;
    srvSetBlockingPolicy(true);
    talk(r);
    r->over = true;
}

static bool spawn(ThreadFunc fn, void *arg)
{
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    return threadCreate(fn, arg, 0x4000, prio + 1, -2, true) != NULL;
}

bool moduleAsk(bool sync)
{
    if (s_run) return false;
#ifdef SS_EMU
    s_fake = fakeSpeed() != 0;
    for (u32 i = 0; i < g_count && s_fake; i++) g_titles[i].installed |= gamesChosen(&g_titles[i]);
#endif
    Run *r = calloc(1, sizeof(*r));
    if (!r) return false;
    r->reply.sync = sync;
    LightLock_Init(&r->lock);
    r->seenAt = osGetTime();
    if (!spawn(runThread, r)) { free(r); return false; }
    s_run = r;
    return true;
}

ModState modulePoll(ModReply *out)
{
    Run *r = s_run;
    if (!r) return MOD_NONE;
    if (r->over) {
        *out = r->reply;
        free(r);
        s_run = NULL;
        return MOD_DONE;
    }
    if (r->beats != r->seen) { r->seen = r->beats; r->seenAt = osGetTime(); }
    if (osGetTime() - r->seenAt < STUCK_MS) return MOD_BUSY;
    *out = (ModReply){.sync = r->reply.sync};
    snprintf(out->msg, sizeof(out->msg), T("El módulo no responde (al %s). Reinicia la consola y revisa /3ds/SaveSync/log.txt."), r->step ? T(r->step) : T("empezar"));
    s_run = NULL; // the thread is still waiting with its own: it can't be freed
    return MOD_STUCK;
}

bool moduleNow(ModNow *out)
{
    Run *r = s_run;
    if (!r || !r->tells) return false;
    LightLock_Lock(&r->lock);
    *out = r->now;
    LightLock_Unlock(&r->lock);
    return true;
}

void moduleStop(void)
{
    if (s_run) s_run->stop = true;
}

void moduleLeave(void)
{
    if (s_run) s_run->leave = true;
}

static void reloadThread(void *arg)
{
    Handle port = (Handle)(uintptr_t)arg;
    call(port, SS_CMD_RELOAD, NULL);
    svcCloseHandle(port);
}

void moduleReload(void)
{
    Handle port;
    if (R_FAILED(svcConnectToPort(&port, SS_PORT))) return;
    if (!spawn(reloadThread, (void *)(uintptr_t)port)) svcCloseHandle(port);
}

bool moduleUpdate(void)
{
    FILE *f = fopen(SD(SS_MODULE_CXI), "rb");
    if (!f) return false;
    fclose(f);
    // Only what stays running needs a reboot. The clock's module does its job at boot and exits.
    bool changed = installFile("romfs:/savesync.cxi", SD(SS_MODULE_CXI)) == 1 && moduleRunning();
    if (clockCity() >= 0) installFile("romfs:/clock.cxi", SD(SS_CLOCK_CXI));
    changed |= updatePm() == 1;
    changed |= bringPmBack() == 1;
    helpPm(installedPm() == 1);
    return changed;
}

bool moduleSetAuto(char *msg, size_t cap)
{
    s_msg = msg;
    s_cap = cap;
    int have = installedPm();
    if (have == 2) {
        say(T("Ya hay un pm.cxi de otro proyecto en /luma/sysmodules. No se ha modificado."));
        return false;
    }
    if (have == 1) {
        bool ok = remove(SD(SS_PM_CXI)) == 0;
        remove(SD(LUMA_PM_AWAY));
        helpPm(false);
        say(ok ? T("Arranque automático desactivado.") : T("No se pudo borrar pm.cxi."));
        moduleRefresh();
        return ok;
    }
    if (!lumaReady()) return false;
    const char *pm = pmForLuma();
    if (!pm) { say(T("Todavía no está disponible")); return false; } // the app explains it before getting here
    bool ok = installFile("romfs:/savesync.cxi", SD(SS_MODULE_CXI)) >= 0 && installFile(pm, SD(SS_PM_CXI)) >= 0;
    if (!ok) say(T("No se pudo copiar a la SD."));
    else say(T("Activado: funcionará al reiniciar. Antes de actualizar Luma, consulta en Ajustes con qué versiones es compatible."));
    if (ok) { remove(SD(LUMA_PM_AWAY)); helpPm(true); }
    moduleRefresh();
    return ok;
}

// ---- Luma's plugins ----

static bool hasPlugin(const char *dir)
{
    DIR *d = opendir(dir);
    bool yes = false;
    for (struct dirent *e; d && !yes && (e = readdir(d));) {
        const char *dot = strrchr(e->d_name, '.');
        yes = dot && strcasecmp(dot, ".3gx") == 0;
    }
    if (d) closedir(d);
    return yes;
}

// The same places where Luma looks: /luma/plugins/default.3gx, for all of them, and a folder for each game.
bool lumaPlugins(char *which, size_t cap)
{
    s64 on = 0;
    size_t n = 0;
    bool any = false;
    char path[300];
#ifdef SS_EMU
    on = 1;
#else
    svcGetSystemInfo(&on, 0x10000, 0x180);
#endif
    snprintf(which, cap, "%s", on & 1 ? "on, but there are none" : "off");
    DIR *d = on & 1 ? opendir(SD("/luma/plugins")) : NULL;
    for (struct dirent *e; d && n + 24 < cap && (e = readdir(d));) {
        bool all = strcasecmp(e->d_name, "default.3gx") == 0;
        snprintf(path, sizeof(path), "%s/%s", SD("/luma/plugins"), e->d_name);
        if (!all && (strlen(e->d_name) != 16 || !hasPlugin(path))) continue;
        n += snprintf(which + n, cap - n, "%s%s", any ? ", " : "", all ? "all games" : e->d_name);
        any = true;
    }
    if (d) closedir(d);
    return any;
}
