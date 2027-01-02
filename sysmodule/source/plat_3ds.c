// common/plat.h for the console. Only used by the worker thread.
#include <3ds.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "light.h"
#include "folder.h"
#include "gate.h"
#include "luma.h"
#include "newslang.h"
#include "pack.h"
#include "savesync.h"
#include "sha256.h"

#define N(s) s // to be translated later, with T

static FS_Path ascii(const char *p) { return fsMakePath(PATH_ASCII, p); }
static FS_Path wide(const u16 *p) { return fsMakePath(PATH_UTF16, p); }

// ---- SD card ----

static bool openAt(FS_Archive a, FS_Path p, u32 flags, PlFile *f)
{
    Handle h;
    if (R_FAILED(FSUSER_OpenFile(&h, a, p, flags, 0))) return false;
    *f = h;
    return true;
}

bool plExists(const char *path)
{
    PlFile f;
    if (!openAt(gateSd(), ascii(path), FS_OPEN_READ, &f)) return false;
    FSFILE_Close((Handle)f);
    return true;
}

bool plOpenRead(const char *path, PlFile *f, uint32_t *size)
{
    u64 n = 0;
    if (!openAt(gateSd(), ascii(path), FS_OPEN_READ, f)) return false;
    if (R_FAILED(FSFILE_GetSize((Handle)*f, &n)) || n > 0x7FFFFFFF) { FSFILE_Close((Handle)*f); return false; }
    *size = (u32)n;
    return true;
}

bool plOpenWrite(const char *path, PlFile *f)
{
    FSUSER_DeleteFile(gateSd(), ascii(path));
    return openAt(gateSd(), ascii(path), FS_OPEN_WRITE | FS_OPEN_CREATE, f);
}

bool plRead(PlFile f, uint32_t off, void *buf, uint32_t len)
{
    u32 got = 0;
    return len == 0 || (R_SUCCEEDED(FSFILE_Read((Handle)f, &got, off, buf, len)) && got == len);
}

bool plWrite(PlFile f, uint32_t off, const void *buf, uint32_t len)
{
    u32 done = 0;
    return len == 0 || (R_SUCCEEDED(FSFILE_Write((Handle)f, &done, off, buf, len, FS_WRITE_FLUSH)) && done == len);
}

bool plClose(PlFile f) { return R_SUCCEEDED(FSFILE_Close((Handle)f)); }
bool plDelete(const char *path) { return R_SUCCEEDED(FSUSER_DeleteFile(gateSd(), ascii(path))); }

bool plRename(const char *from, const char *to)
{
    FSUSER_DeleteFile(gateSd(), ascii(to));
    return R_SUCCEEDED(FSUSER_RenameFile(gateSd(), ascii(from), gateSd(), ascii(to)));
}

// ---- Saves ----

bool plCanWrite(void) { return gateCanWrite(); }

static uint64_t s_held;
static PlFormat s_format; // of the last one opened for reading
static const SsFolder *s_fold; // the open save is in this folder of the SD card (common/folder.h)

static u16 *addRoot(u16 *o, const char *root)
{
    while (*root) *o++ = (u8)*root++;
    *o = 0;
    return o;
}

// A path of the open save.
static FS_Path inSave(const u16 *p)
{
    static u16 full[600];
    if (!s_fold) return wide(p);
    u16 *o = addRoot(full, s_fold->root);
    if (p[0] == '/' && p[1] == 0) return wide(full);
    while (*p && o < full + sizeof(full) / 2 - 1) *o++ = *p++;
    *o = 0;
    return wide(full);
}

static Result rootThere(const SsFolder *f)
{
    Handle d;
    Result res = FSUSER_OpenDirectory(&d, gateSd(), ascii(f->root));
    if (R_SUCCEEDED(res)) FSDIR_Close(d);
    return res;
}

PlStatus plHold(uint64_t tid)
{
    if (!gateTake(tid, true)) return PL_BUSY;
    s_held = tid;
    return PL_OK;
}

void plRelease(void) { s_held = 0; gateDrop(); }

PlStatus plSaveOpen(uint64_t tid, bool write, PlSave *s)
{
    u32 path[3] = {MEDIATYPE_SD, (u32)tid, (u32)(tid >> 32)};
    FS_Path p = {PATH_BINARY, sizeof(path), path};
    FS_Archive a;
    if (s_held ? s_held != tid : write || !gateTake(tid, false)) return PL_BUSY;
    u32 total;
    s_format = (PlFormat){0};
    s_fold = ssFolder(tid);
    if (s_fold) {
        Result there = rootThere(s_fold);
        if (R_SUCCEEDED(there)) { *s = gateSd(); return PL_OK; }
        s_fold = NULL;
        if (!s_held) gateDrop();
        return R_SUMMARY(there) == RS_NOTFOUND ? PL_NOSAVE : PL_ERR;
    }
    if (!write && R_FAILED(FSUSER_GetFormatInfo(&total, &s_format.dirs, &s_format.files, &s_format.dup, ARCHIVE_USER_SAVEDATA, p)))
        s_format = (PlFormat){0};
    Result res = FSUSER_OpenArchive(&a, ARCHIVE_USER_SAVEDATA, p);
    if (R_SUCCEEDED(res)) { *s = a; return PL_OK; }
    if (!s_held) gateDrop();
    if (SS_NO_SAVE(res)) return PL_NOSAVE;
    logLine("no se pudo abrir la partida %08lX: 0x%08lX", (u32)tid, (u32)res);
    return PL_ERR;
}

PlFormat plSaveFormat(PlSave s) { (void)s; return s_format; }

// Size of the name tables, worked out the way games do it (3dbrew, RomFS).
static u32 buckets(u32 n)
{
    static const u8 p[] = {3, 5, 7, 11, 13, 17};
    if (n < 3) return 3;
    if (n < 20) return n | 1;
    for (n |= 1;; n += 2) {
        u32 i = 0;
        while (i < sizeof(p) && n % p[i]) i++;
        if (i == sizeof(p)) return n;
    }
}

PlStatus plSaveCreate(uint64_t tid, PlFormat f)
{
    u32 path[3] = {MEDIATYPE_SD, (u32)tid, (u32)(tid >> 32)};
    FS_Path p = {PATH_BINARY, sizeof(path), path};
    if (s_held != tid) return PL_BUSY;
    const SsFolder *fold = ssFolder(tid);
    if (fold) { // only its folder is missing
        char dir[64];
        for (u32 i = 1; i < sizeof(dir) && fold->root[i - 1]; i++) {
            if (fold->root[i] != '/' && fold->root[i]) continue;
            memcpy(dir, fold->root, i);
            dir[i] = 0;
            FSUSER_CreateDirectory(gateSd(), ascii(dir), 0);
        }
        return R_SUCCEEDED(rootThere(fold)) ? PL_OK : PL_NOSAVE;
    }
    if (!plSaveUnused(tid)) { logLine("%08lX: no parece un hueco sin estrenar; no se toca", (u32)tid); return PL_NOSAVE; }
    // 0x200 is the block size, the one every game uses; the console already knows the total.
    Result res = FSUSER_FormatSaveData(ARCHIVE_USER_SAVEDATA, p, 0x200, f.dirs, f.files, buckets(f.dirs), buckets(f.files), f.dup);
    logLine("%08lX: crear la partida (%lu carpetas, %lu ficheros, doble %d): 0x%08lX", (u32)tid, f.dirs, f.files, f.dup, (u32)res);
    return R_SUCCEEDED(res) ? PL_OK : PL_NOSAVE;
}

void plSaveClose(PlSave s)
{
    if (!s_fold) FSUSER_CloseArchive(s);
    s_fold = NULL;
    if (!s_held) gateDrop();
}

bool plSaveCommit(PlSave s)
{
    return s_fold || R_SUCCEEDED(FSUSER_ControlArchive(s, ARCHIVE_ACTION_COMMIT_SAVE_DATA, NULL, 0, NULL, 0));
}

bool plSaveDirOpen(PlSave s, const uint16_t *path, PlDir *d)
{
    Handle h;
    if (R_FAILED(FSUSER_OpenDirectory(&h, s, inSave(path)))) return false;
    *d = h;
    return true;
}

int plSaveDirNext(PlDir d, PlDirEnt *e)
{
    static FS_DirectoryEntry ent;
    u32 got = 0;
    if (R_FAILED(FSDIR_Read((Handle)d, &got, 1, &ent))) return -1; // an error is not an empty folder
    if (got == 0) return 0;
    _Static_assert(sizeof(ent.name) == sizeof(e->name), "FS_DirectoryEntry");
    memcpy(e->name, ent.name, sizeof(e->name));
    e->isDir = (ent.attributes & FS_ATTRIBUTE_DIRECTORY) != 0;
    e->size = (u32)ent.fileSize;
    return 1;
}

void plSaveDirClose(PlDir d) { FSDIR_Close((Handle)d); }

bool plSaveFileOpen(PlSave s, const uint16_t *path, bool create, uint32_t size, PlFile *f)
{
    FS_Path p = inSave(path);
    if (!create) return openAt(s, p, FS_OPEN_READ, f);
    if (size == 0) return openAt(s, p, FS_OPEN_WRITE | FS_OPEN_CREATE, f);
    return R_SUCCEEDED(FSUSER_CreateFile(s, p, 0, size)) && openAt(s, p, FS_OPEN_WRITE, f);
}

bool plSaveMkdir(PlSave s, const uint16_t *path) { return R_SUCCEEDED(FSUSER_CreateDirectory(s, inSave(path), 0)); }

bool plSaveRemove(PlSave s, const uint16_t *path, bool isDir)
{
    return R_SUCCEEDED(isDir ? FSUSER_DeleteDirectoryRecursively(s, inSave(path)) : FSUSER_DeleteFile(s, inSave(path)));
}

bool plSecureGet(uint64_t tid, bool *has, uint64_t *value)
{
    *has = false;
    *value = 0;
    Result res = FSUSER_GetSaveDataSecureValue(has, value, SECUREVALUE_SLOT_SD, (u32)(tid >> 8) & 0xFFFFFF, (u8)tid);
    if (R_FAILED(res)) logLine("no se pudo leer el valor seguro de %08lX: 0x%08lX", (u32)tid, (u32)res);
    return R_SUCCEEDED(res);
}

bool plSecureSet(uint64_t tid, bool has, uint64_t value)
{
    Result res;
    if (has) res = FSUSER_SetSaveDataSecureValue(value, SECUREVALUE_SLOT_SD, (u32)(tid >> 8) & 0xFFFFFF, (u8)tid);
    else {
        u64 in = ((u64)SECUREVALUE_SLOT_SD << 32) | (u32)tid;
        u8 existed = 0;
        res = FSUSER_ControlSecureSave(SECURESAVE_ACTION_DELETE, &in, sizeof(in), &existed, sizeof(existed));
    }
#ifndef SS_EMU // the emulator says yes and stores nothing
    // With a wrong value the game would erase the save: check that it was stored.
    bool nowHas;
    uint64_t nowValue;
    if (R_SUCCEEDED(res) && (!plSecureGet(tid, &nowHas, &nowValue) || nowHas != has || (has && nowValue != value))) return false;
#endif
    return R_SUCCEEDED(res);
}

// ---- Everything else ----

bool plTitleName(uint64_t tid, char *out, uint32_t cap)
{
    static const u32 filePath[5] = {0, 0, 2, 0x6E6F6369 /* "icon" */, 0};
    static const u8 langs[] = {CFG_LANGUAGE_EN, CFG_LANGUAGE_ES, CFG_LANGUAGE_JP};
    u32 arcPath[4] = {(u32)tid, (u32)(tid >> 32), MEDIATYPE_SD, 0};
    FS_Path arc = {PATH_BINARY, sizeof(arcPath), arcPath}, file = {PATH_BINARY, sizeof(filePath), filePath};
    Handle f;
    u32 got = 0;
    out[0] = '\0';
    if (R_FAILED(FSUSER_OpenFileDirectly(&f, ARCHIVE_SAVEDATA_AND_CONTENT, arc, file, FS_OPEN_READ, 0))) return false;
    Result res = FSFILE_Read(f, &got, 0, g_io, 0x36C0); // the SMDH has to be read in full
    FSFILE_Close(f);
    if (R_FAILED(res) || got != 0x36C0 || memcmp(g_io, "SMDH", 4) != 0) return false;
    for (u32 i = 0; i < sizeof(langs); i++) {
        u16 *raw = (u16 *)(g_io + 8 + langs[i] * 0x200);
        raw[0x3F] = 0;
        ssize_t n = utf16_to_utf8((u8 *)out, raw, cap - 1);
        if (n <= 0 || n > (ssize_t)cap - 1) continue;
        out[n] = '\0';
        for (char *c = out; *c; c++) if (*c == '\n' || *c == '\r') *c = ' ';
        return true;
    }
    out[0] = '\0';
    return true;
}

// Memory on loan for the sockets, only while syncing. All the background modules share what there is, and on an
// Old 3DS it is little. On a real console 384 KB were no faster than this.
#ifndef SOC_ADDR // tests/emu_engine.c changes it: that area is the heap there
#define SOC_ADDR 0x08000000
#endif
#define SOC_SIZE 0x20000
#define SOC_LEAST 0x10000 // slower, but it works; 32 KB are refused
static u32 s_mem; // how much there is
static bool s_soc;

static bool registered(const char *name)
{
#ifdef SS_EMU // the emulator doesn't implement this query
    (void)name;
    return true;
#endif
    bool yes = false;
    return R_SUCCEEDED(srvIsServiceRegistered(&yes, name)) && yes;
}

// On closing the lid, ndm takes the Wi-Fi away for StreetPass, and nothing can be uploaded. This is
// how Rosalina prevents it. Only for as long as the upload lasts: with this on, a game couldn't play
// with other consoles nearby. The connection is asked for right away, while the save is being read.
#define HOLD_WAIT_MS 12000
static bool s_ndm, s_ac;
static Handle s_acDone;
static u64 s_heldAt;

static u32 heldMs(void) { return (u32)((svcGetSystemTick() - s_heldAt) / (SYSCLOCK_ARM11 / 1000)); }

void plNetHold(void)
{
    static acuConfig cfg;
    u32 st = 0, wifi = 0;
    s_heldAt = svcGetSystemTick();
    if (!registered("ndm:u") || !registered("ac:u") || R_FAILED(ndmuInit())) return;
    Result res = NDMU_EnterExclusiveState(NDM_EXCLUSIVE_STATE_INFRASTRUCTURE), lock = -1, con = -1;
    if (R_FAILED(res)) { // the game has it for itself: leave it alone
        ndmuExit();
        logLine("wifi con la tapa: lo tiene el juego (0x%08lX)", (u32)res);
        return;
    }
    s_ndm = true;
    lock = NDMU_LockState();
    s_ac = R_SUCCEEDED(acInit());
    if (s_ac) {
        ACU_GetStatus(&st);
        ACU_GetWifiStatus(&wifi);
        memset(&cfg, 0, sizeof(cfg));
        if (R_SUCCEEDED(ACU_CreateDefaultConfig(&cfg)) && R_SUCCEEDED(svcCreateEvent(&s_acDone, RESET_ONESHOT))) {
            ACU_SetNetworkArea(&cfg, 2);
            ACU_SetAllowApType(&cfg, (u8)AC_AP_TYPE_ALL);
            ACU_SetRequestEulaVersion(&cfg);
            con = ACU_ConnectAsync(&cfg, s_acDone);
            if (R_FAILED(con)) { svcCloseHandle(s_acDone); s_acDone = 0; }
        }
    }
    logLine("wifi con la tapa: estado %lu/%lu, fijar 0x%08lX, conectar 0x%08lX", st, wifi, (u32)lock, (u32)con);
}

static bool settling(ndmState s)
{
    return s == NDM_STATE_INFRASTRUCTURE_CONNECTING || (s >= NDM_STATE_INFRASTRUCTURE_SUSPENDING && s <= NDM_STATE_INFRASTRUCTURE_FORCE_DISCONNECTING) ||
           s == NDM_STATE_CEC_FORCE_SUSPENDING || s == NDM_STATE_CEC_SUSPENDING;
}

void plNetLetGo(void)
{
    if (s_acDone) svcCloseHandle(s_acDone);
    if (s_ac) acExit();
    if (s_ndm) {
        NDMU_UnlockState();
        NDMU_LeaveExclusiveState();
        // The console is about to sleep: better not in the middle of connecting or disconnecting. It takes a moment.
        ndmState st = NDM_STATE_INITIAL;
        for (int i = 0; i < 20 && R_SUCCEEDED(NDMU_GetCurrentState(&st)) && settling(st); i++) svcSleepThread(50 * 1000 * 1000LL);
        if (settling(st)) logLine("wifi con la tapa: sin asentarse (%d)", (int)st);
        ndmuExit();
    }
    s_acDone = 0;
    s_ac = s_ndm = false;
}

// Until the connection that was asked for is ready.
static void waitHeld(void)
{
    u32 err = 0;
    if (!s_acDone) return;
    Result res = -1;
    while (heldMs() < HOLD_WAIT_MS && !gateCancelled()) {
        res = svcWaitSynchronization(s_acDone, 100 * 1000 * 1000LL);
        if (R_SUCCEEDED(res) && R_DESCRIPTION(res) != RD_TIMEOUT) break;
        res = -1;
    }
    ACU_GetLastErrorCode(&err);
    logLine("wifi con la tapa: %s a los %lu ms (%lu)", res == 0 ? "respuesta" : "sin respuesta", heldMs(), err);
    svcCloseHandle(s_acDone);
    s_acDone = 0;
}

bool plNetUp(void)
{
    u32 st = 0, wifi = 0, tmp;
    waitHeld();
    // The connection isn't forced: if the console is offline, it will be retried.
    if (!registered("ac:u") || !registered("soc:U") || R_FAILED(acInit())) return false;
    Result res = ACU_GetStatus(&st);
    if (R_SUCCEEDED(res)) res = ACU_GetWifiStatus(&wifi);
    acExit();
    if (R_FAILED(res) || !wifi || st == 1) return false; // the way Rosalina checks it
    for (u32 size = SOC_SIZE; size >= SOC_LEAST && !s_soc; size /= 2) { // if there isn't enough for all of it, half will do
        res = svcControlMemory(&tmp, SOC_ADDR, 0, size, MEMOP_ALLOC, MEMPERM_READ | MEMPERM_WRITE);
        if (R_FAILED(res)) continue;
        s_mem = size;
        res = socInit((u32 *)SOC_ADDR, size);
        s_soc = R_SUCCEEDED(res);
        if (!s_soc) plNetDown();
    }
    static Result last; // only when it changes: on opening the lid it asks every 3 s
    static u32 had = SOC_SIZE;
    if (s_soc ? s_mem != had : res != last)
        logLine("memoria para la red: %luK, 0x%08lX, libre BASE=%luK", s_mem / 1024, (u32)res, osGetMemRegionFree(MEMREGION_BASE) / 1024);
    last = res;
    if (s_soc) had = s_mem;
    return s_soc;
}

void plNetDown(void)
{
    u32 tmp;
    if (s_soc) socExit();
    if (s_mem) svcControlMemory(&tmp, SOC_ADDR, 0, s_mem, MEMOP_FREE, 0);
    s_soc = false;
    s_mem = 0;
}

bool plTimeFor(uint32_t secs, bool up) { return gateTimeFor(secs, up); }
bool plCancelled(void) { return gateCancelled(); }

void plServerAlive(void) { gateServerAlive(); }
SsResult plTired(uint64_t tid, uint32_t version) { return gateTired(tid, version); }
void plOutcome(uint64_t tid, uint32_t version, SsResult r) { gateOutcome(tid, version, r); }
uint32_t plAppEpoch(void) { return gateEpoch(); }
uint32_t plPlayed(uint64_t tid) { return gatePlayed(tid); }

// ---- Notifications in the HOME menu ----

#define NEWS_MAX 6
static struct { u64 tid; PlNewsKind kind; } s_news[NEWS_MAX];
static u32 s_newsCount;

void plNews(uint64_t tid, PlNewsKind kind)
{
    if (s_newsCount < NEWS_MAX) { s_news[s_newsCount].tid = tid; s_news[s_newsCount].kind = kind; }
    s_newsCount++;
}

static u32 toWide(u16 *out, u32 cap, const char *s)
{
    ssize_t n = utf8_to_utf16(out, (const u8 *)s, cap - 1);
    if (n < 0) n = 0;
    if (n > (ssize_t)cap - 1) n = cap - 1;
    out[n] = 0;
    return (u32)n;
}

// Like NEWS_AddNotification, but saying that the notification comes from the app: otherwise it
// shows a question mark instead of its icon.
static Result addNotification(const NotificationHeader *h, const u16 *body, u32 bodyBytes)
{
    Handle news;
    Result res = srvGetServiceHandle(&news, "news:s");
    if (R_FAILED(res)) return res;
    u32 *cmd = getThreadCommandBuffer();
    cmd[0] = IPC_MakeHeader(1, 3, 6);
    cmd[1] = sizeof(*h);
    cmd[2] = bodyBytes;
    cmd[3] = 0;
    cmd[4] = IPC_Desc_Buffer(sizeof(*h), IPC_BUFFER_R);
    cmd[5] = (u32)h;
    cmd[6] = IPC_Desc_Buffer(bodyBytes, IPC_BUFFER_R);
    cmd[7] = (u32)body;
    cmd[8] = IPC_Desc_Buffer(0, IPC_BUFFER_R);
    cmd[9] = 0;
    res = svcSendSyncRequest(news);
    if (R_SUCCEEDED(res)) res = (Result)cmd[1];
    svcCloseHandle(news);
    return res;
}

// In the language of the app, that leaves it written on the SD card. English if there is nothing there.
static u32 s_lang;
static const char *T(const char *s)
{
    if (s_lang < sizeof(s_newsLangs) / sizeof(*s_newsLangs))
        for (u32 i = 0; i < NEWS_TEXTS; i++) if (strcmp(s_newsKeys[i], s) == 0) return s_newsLangs[s_lang].text[i];
    return s;
}

static void readLang(void)
{
    char code[3] = "en";
    uint32_t size;
    PlFile f;
    if (plOpenRead(SS_LANG_FILE, &f, &size)) {
        if (!plRead(f, 0, code, 2)) memcpy(code, "en", 2);
        plClose(f);
    }
    for (s_lang = 0; s_lang < sizeof(s_newsLangs) / sizeof(*s_newsLangs) && strcmp(s_newsLangs[s_lang].code, code) != 0; s_lang++) {} // past the end: Spanish
}

static bool notify(const char *title, const char *text)
{
    static u16 body[1200];
    static NotificationHeader h;
    u32 bodyLen = toWide(body, 1200, text);
    memset(&h, 0, sizeof(h));
    h.dataSet = h.unread = true;
    h.processID = SS_APP_TID;
    h.time = osGetTime() - 3155673600000ULL; // from 1900 to 2000
    toWide(h.title, 32, title);
    Result res = addNotification(&h, body, (bodyLen + 1) * 2);
    if (R_FAILED(res)) logLine("no se pudo avisar: 0x%08lX", (u32)res);
    return R_SUCCEEDED(res);
}

void newsHello(void)
{
    static bool done;
    PlFile f;
    if (done || !registered("news:s")) return;
    done = true; // whatever happens, not again until the next boot
    // First the mark: if it can't be written, it would come back on every boot.
    if (plExists(SS_HELLO_FILE) || !plOpenWrite(SS_HELLO_FILE, &f)) return;
    bool ok = plWrite(f, 0, "1", 1);
    if (!plClose(f) || !ok) return;
    readLang();
    if (!notify(T("Resume está activado"), T("Tus partidas ya se sincronizan solas, sin abrir la app.\n\nSi un juego tiene dos partidas distintas, recibirás un aviso como este para que elijas cuál conservar. Si no recibes ninguno, todo va bien.\n\nAhora no tienes que hacer nada."))) plDelete(SS_HELLO_FILE);
}

void newsPost(bool show)
{
    static const char *const what[] = {
        [PL_NEWS_CHOOSE] = N("%s: hay dos partidas distintas, la de esta consola y la de la nube. Abre Resume y elige cuál conservar.\n\n"),
        [PL_NEWS_OPEN] = N("%s: no se ha podido poner la partida de la nube. Abre el juego una vez, ciérralo y abre Resume.\n\n"),
        [PL_NEWS_PAIR] = N("Esta consola ya no puede guardar en la nube. Abre Resume, ve a Ajustes, Servidor, y conéctala otra vez.\n\n"),
        [PL_NEWS_LUMA] = N("Ya está disponible Luma %s, pero el arranque automático de Resume aún no es compatible. Si actualizas Luma, se desactivará hasta que haya un Resume compatible.\n\n"),
    };
    static char text[1200], name[100];
    u32 count = s_newsCount;
    int n = 0;
    s_newsCount = 0;
    if (!show || !count || !registered("news:s")) return;
    readLang();
    for (u32 i = 0; i < count && i < NEWS_MAX && n < (int)sizeof(text) - 260; i++) {
        if (s_news[i].kind == PL_NEWS_LUMA) lumaText((u32)s_news[i].tid, name);
        else if (s_news[i].tid && (!plTitleName(s_news[i].tid, name, sizeof(name)) || !name[0])) ssFormatTid(s_news[i].tid, name);
        n += snprintf(text + n, sizeof(text) - n, T(what[s_news[i].kind]), name);
    }
    if (count > NEWS_MAX) snprintf(text + n, sizeof(text) - n, T("Y %lu más."), count - NEWS_MAX);
    notify(s_news[0].kind == PL_NEWS_CHOOSE ? T("Elige una partida") : s_news[0].kind == PL_NEWS_LUMA ? T("No actualices Luma todavía") : T("Resume te necesita"), text);
}

// ---- Notification light ----
//
// What it looks like is in light.c, and which one this console wants, in a file that the app writes.
void plLight(PlLight what)
{
    static Light s_light; // the one that was put on, even if it is changed in the meantime
    if (what == PL_LIGHT_BUSY) {
        char text[32];
        u32 size;
        PlFile f;
        s_light = (Light){0};
        if (plOpenRead(SS_LIGHT_FILE, &f, &size)) {
            if (size <= sizeof(text) && plRead(f, 0, text, size)) s_light = lightParse(text, size);
            plClose(f);
        }
    }
    if (s_light.mode == LIGHT_NONE || !registered("ptm:sysm")) return;
    lightSend(what == PL_LIGHT_BUSY ? lightOn(s_light) : what == PL_LIGHT_DONE ? lightDone(s_light) : lightOff());
}
void plMoved(void) {}

int plBattery(void)
{
    Handle ptm;
    if (!registered("ptm:sysm") || R_FAILED(srvGetServiceHandle(&ptm, "ptm:sysm"))) return -1;
    u32 *cmd = getThreadCommandBuffer();
    cmd[0] = IPC_MakeHeader(7, 0, 0); // GetBatteryLevel
    int level = R_SUCCEEDED(svcSendSyncRequest(ptm)) && R_SUCCEEDED((Result)cmd[1]) ? (int)(cmd[2] & 0xFF) : -1;
    svcCloseHandle(ptm);
    return level;
}

bool plLidOpen(void)
{
    Handle ptm;
    if (!registered("ptm:sysm") || R_FAILED(srvGetServiceHandle(&ptm, "ptm:sysm"))) return false;
    u32 *cmd = getThreadCommandBuffer();
    cmd[0] = IPC_MakeHeader(6, 0, 0); // GetShellState
    bool open = R_SUCCEEDED(svcSendSyncRequest(ptm)) && R_SUCCEEDED((Result)cmd[1]) && (cmd[2] & 0xFF);
    svcCloseHandle(ptm);
    return open;
}

bool plSleepReply(bool stay)
{
    Handle ptm;
    if (R_FAILED(srvGetServiceHandle(&ptm, "ptm:sysm"))) return false;
    u32 *cmd = getThreadCommandBuffer();
    cmd[0] = IPC_MakeHeader(0x402, 1, 2); // ReplyToSleepQuery
    cmd[1] = stay;
    cmd[2] = IPC_Desc_CurProcessId();
    bool sent = R_SUCCEEDED(svcSendSyncRequest(ptm)); // if ptm says it is no longer waiting, fine too
    svcCloseHandle(ptm);
    return sent;
}

void plLog(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    logV(fmt, ap);
    va_end(ap);
}
