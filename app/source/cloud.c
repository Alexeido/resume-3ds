#include "cloud.h"
#include "ghapp.h"
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <sys/stat.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "pack.h"
#include "games.h"
#include "icondb.h"
#include "module.h"
#include "net.h"
#include "plat.h"
#include "report.h"
#include "sha256.h"
#include "ui.h"
#include "update.h"
#include "lang.h"

#define SOC_SIZE 0x100000

SaveVersion g_history[HISTORY_MAX];
u32 g_historyCount;

static Job s_job;
static Thread s_thread;
static volatile bool s_done;
static char s_small[16384];
char g_overview[192 * 1024];
u32 g_overviewLen;
// Where the response in progress goes.
static char *s_reply = s_small;
static u32 s_len, s_cap = sizeof(s_small);

// What common/proto.c and common/net.c need.
uint8_t g_io[16384];
static volatile bool s_cancel;
bool plTimeFor(uint32_t secs, bool up) { (void)secs; (void)up; return true; }
bool plCancelled(void) { return s_cancel; }
void plServerAlive(void) {}

// Files: only common/github.c uses them, for the token. Paths without "sdmc:".
static FILE *sdOpen(const char *path, const char *mode)
{
    char p[96];
    snprintf(p, sizeof(p), "sdmc:%s", path);
    return fopen(p, mode);
}
bool plOpenRead(const char *path, PlFile *f, uint32_t *size)
{
    FILE *h = sdOpen(path, "rb");
    if (!h) return false;
    fseek(h, 0, SEEK_END);
    *size = (uint32_t)ftell(h);
    *f = (PlFile)h;
    return true;
}
bool plOpenWrite(const char *path, PlFile *f) { return (*f = (PlFile)sdOpen(path, "wb")) != 0; }
bool plRead(PlFile f, uint32_t off, void *buf, uint32_t len) { return fseek((FILE *)f, off, SEEK_SET) == 0 && fread(buf, 1, len, (FILE *)f) == len; }
bool plWrite(PlFile f, uint32_t off, const void *buf, uint32_t len) { return fseek((FILE *)f, off, SEEK_SET) == 0 && fwrite(buf, 1, len, (FILE *)f) == len; }
bool plClose(PlFile f) { return fclose((FILE *)f) == 0; }
bool plRename(const char *from, const char *to)
{
    char a[96], b[96];
    snprintf(a, sizeof(a), "sdmc:%s", from);
    snprintf(b, sizeof(b), "sdmc:%s", to);
    remove(b); // on the SD card, rename does not replace
    return rename(a, b) == 0;
}
bool plDelete(const char *path)
{
    char p[96];
    snprintf(p, sizeof(p), "sdmc:%s", path);
    return remove(p) == 0;
}
#define NET_LOG     SD(SS_DIR "/red.txt")
#define NET_LOG_MAX (64 * 1024) // then it starts again; the module's has its own limit
static FILE *netLog(void)
{
    struct stat st;
    return fopen(NET_LOG, stat(NET_LOG, &st) == 0 && st.st_size > NET_LOG_MAX ? "w" : "a");
}

void plLog(const char *fmt, ...)
{
    FILE *f = netLog();
    if (!f) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(f, fmt, ap);
    va_end(ap);
    fputc('\n', f);
    fclose(f);
}

static bool keep(void *ctx, const void *data, uint32_t len)
{
    (void)ctx;
    if (len > s_cap - 1 - s_len) return false;
    memcpy(s_reply + s_len, data, len);
    s_len += len;
    return true;
}

static SsResult talk(SsSession *s, const char *path, const char *body, u32 len, int *status)
{
    SsReq q = {.method = body ? "POST" : "GET", .path = path, .text = body ? body : "", .len = len, .maxReply = s_cap - 1, .sink = keep};
    s_len = 0;
    SsResult r = ssRequest(s, &q, status);
    s_reply[s_len] = '\0';
    return r;
}

static SsResult call(SsSession *s, const char *method, const char *path, int *status)
{
    SsReq q = {.method = method, .path = path, .text = "", .maxReply = s_cap - 1, .sink = keep};
    s_len = 0;
    SsResult r = ssRequest(s, &q, status);
    s_reply[s_len] = '\0';
    return r;
}

static SsResult getHistory(SsSession *s, const char *tid, int *status)
{
    char path[64], w[8], slug[40];
    snprintf(path, sizeof(path), "/v1/history/%s?now=%lu", tid, localNow());
    SsResult r = call(s, "GET", path, status);
    if (r != SS_OK || *status != 200) return r;
    const char *p = s_reply, *end = s_reply + s_len;
    u32 n = 0;
    while (n < HISTORY_MAX) {
        SaveVersion v;
        const char *line = p;
        if (!ssNumber(&p, end, &v.version)) { p = line; break; }
        if (!ssNumber(&p, end, &v.time) || !ssNumber(&p, end, &v.size) || !ssNumber(&p, end, &v.pinned) ||
            !ssDeviceName(&p, end, v.device) || !ssWord(&p, end, slug, sizeof(slug)) || !ssNumber(&p, end, &v.saved)) return SS_ERR_PROTO;
        v.design = uiDesign(slug);
        g_history[n++] = v;
    }
    g_historyCount = n;
    return ssWord(&p, end, w, sizeof(w)) && strcmp(w, "end") == 0 ? SS_OK : SS_ERR_PROTO;
}

// ---- Icons: ours that the server lacks, and those of games on other consoles ----

#define REC (8 + ICON_BYTES)
#define UP_BATCH 14
#define DOWN_BATCH 30
#define RING 64

static u64 s_ring[RING]; // icons already on the SD card, for the screen to pick up
static volatile u32 s_ringIn, s_ringOut;

bool jobIcon(u64 *tid)
{
    if (s_ringOut == s_ringIn) return false;
    __dmb();
    *tid = s_ring[s_ringOut % RING];
    s_ringOut++;
    return true;
}

typedef struct { u8 rec[REC]; u32 len; } Arriving;

// Each one is kept as soon as it is complete: whatever cuts this short, the ones before it are good.
static bool oneIcon(void *ctx, const void *data, uint32_t len)
{
    Arriving *a = ctx;
    const u8 *p = data;
    while (len) {
        u32 n = REC - a->len < len ? REC - a->len : len;
        memcpy(a->rec + a->len, p, n);
        a->len += n;
        p += n;
        len -= n;
        if (a->len < REC) break;
        char path[80];
        u64 tid;
        a->len = 0;
        memcpy(&tid, a->rec, 8);
        ssGamePath(path, sizeof(path), SD(SS_ICON_DIR), tid, ".bin");
        if (!writeAtomic(path, a->rec + 8, ICON_BYTES)) return false;
        if (s_ringIn - s_ringOut == RING) continue; // it will show up the next time the list is read
        s_ring[s_ringIn % RING] = tid;
        __dmb();
        s_ringIn++;
    }
    return true;
}

static SsResult sendIcons(SsSession *s, const u8 *buf, u32 n)
{
    int status;
    SsResult r = n ? talk(s, "/v1/icons", (const char *)buf, n * REC, &status) : SS_OK;
    return r == SS_OK && n && status != 200 ? SS_ERR_SERVER : r;
}

static SsResult fetchIcons(SsSession *s, const char *tids)
{
    static Arriving a;
    int status;
    if (!tids[0]) return SS_OK;
    a.len = 0;
    SsReq q = {.method = "POST", .path = "/v1/icons/get", .text = tids, .len = strlen(tids), .maxReply = DOWN_BATCH * REC, .sink = oneIcon, .ctx = &a};
    SsResult r = ssRequest(s, &q, &status);
    return r == SS_OK && status != 200 ? SS_ERR_SERVER : r;
}

// With GitHub, the icons of official games come from a public database, and only what isn't there takes up
// room in the repository. If one day it stops answering, the consoles upload theirs, and it is no longer needed.
// (With your own server they don't leave home.) Asked from the screen too: it doesn't use the network.
bool iconPublic(const SsConfig *cfg, u64 tid) { return cfg->repo[0] && dbHas(tid); }

static u32 s_dbSeen; // when it was last there; 0: not read yet

bool iconCheckDue(void)
{
    u32 now = localNow();
    if (!s_dbSeen) {
        unsigned long t = 0;
        FILE *f = fopen(SD(SS_ICONDB_FILE), "r");
        if (f) { if (fscanf(f, "%lu", &t) != 1) t = 0; fclose(f); }
        s_dbSeen = t ? t : 1;
    }
    return now < s_dbSeen || now - s_dbSeen > 86400;
}

static void dbSeen(void)
{
    char t[16];
    if (!iconCheckDue()) return;
    s_dbSeen = localNow();
    writeAtomic(SD(SS_ICONDB_FILE), t, snprintf(t, sizeof(t), "%lu", s_dbSeen));
}

typedef struct { u64 tid; bool has, mine; } IconLine;
static const char *iconLine(const char *p, const char *library, IconLine *out) // "g TID selected icon ..."; NULL: no more
{
    for (; p && *p; p = strchr(p, '\n'), p = p ? p + 1 : NULL) {
        char tid[17];
        if (p[0] != 'g' || strlen(p) < 24) continue;
        memcpy(tid, p + 2, 16);
        tid[16] = '\0';
        if (!ssParseTid(tid, 16, &out->tid)) continue;
        out->has = p[21] == '1';
        out->mine = strstr(library, tid) != NULL;
        p = strchr(p, '\n');
        return p ? p + 1 : "";
    }
    return NULL;
}

static bool iconHere(u64 tid)
{
    char path[80];
    ssGamePath(path, sizeof(path), SD(SS_ICON_DIR), tid, ".bin");
    return access(path, F_OK) == 0;
}

// After OVERVIEW, which says what there is. If it fails they just look worse: it will be done some other time.
static SsResult syncIcons(SsSession *s, const Job *j)
{
    static char ask[DOWN_BATCH * 17 + 1];
    static u16 rec[REC / 2];
    static Arriving a;
    IconLine l;
    u8 *buf = malloc(UP_BATCH * REC);
    u32 up = 0, down = 0;
    int status = 200;
    bool gone = false;
    SsResult r = buf ? SS_OK : SS_ERR_IO;
    ask[0] = '\0';
    if (iconCheckDue())
        for (const char *p = g_overview; r == SS_OK && (p = iconLine(p, j->library, &l));) {
            if (l.has || !l.mine || !iconPublic(&j->cfg, l.tid)) continue;
            SsResult d = dbIcon(l.tid, rec + 4, &status);
            if (d == SS_CANCELLED) r = d;
            else if (d == SS_OK && status == 200) dbSeen();
            else gone = true; // the account has just answered, so it isn't the Wi-Fi
            break;
        }
    dbClose(); // now for the account
    for (const char *p = g_overview; r == SS_OK && (p = iconLine(p, j->library, &l));) {
        if (l.has || !l.mine || (iconPublic(&j->cfg, l.tid) && !gone)) continue;
        memcpy(buf + up * REC, &l.tid, 8);
        if (readIcon(l.tid, (u16 *)(buf + up * REC + 8)) && ++up == UP_BATCH) { r = sendIcons(s, buf, up); up = 0; }
    }
    if (r == SS_OK) r = sendIcons(s, buf, up);
    free(buf);
    for (const char *p = g_overview; r == SS_OK && (p = iconLine(p, j->library, &l));) {
        if (!l.has || l.mine || iconHere(l.tid)) continue;
        char tid[17];
        ssFormatTid(l.tid, tid);
        strcat(strcat(ask, tid), " ");
        if (++down == DOWN_BATCH) { r = fetchIcons(s, ask); down = 0; ask[0] = '\0'; }
    }
    if (r == SS_OK) r = fetchIcons(s, ask);
    dbClose(); // and now the ones that nobody had to upload
    a.len = 0;
    for (const char *p = g_overview; r == SS_OK && (p = iconLine(p, j->library, &l));) {
        if (l.has || l.mine || !iconPublic(&j->cfg, l.tid) || iconHere(l.tid)) continue;
        r = dbIcon(l.tid, rec + 4, &status);
        if (r != SS_OK || status != 200) continue;
        dbSeen();
        memcpy(rec, &l.tid, 8);
        if (!oneIcon(&a, rec, REC)) r = SS_ERR_IO;
    }
    dbClose();
    return r;
}

// ---- Which console this is ----
//
// The device ID comes with the hardware, so it survives a new SD card or a format. It never leaves
// the console as it is: the account gets a slow hash of it, different for every account.
char g_hw[17];

static void findHw(const char *acct)
{
    static char done[17];
    u32 id = 0;
    char text[32];
    u8 h[32], next[32];
    if (strcmp(done, acct) == 0) return;
    g_hw[0] = '\0';
#ifdef SS_EMU
    FILE *f = fopen("sdmc:/hw.txt", "r");
    if (f) { if (fscanf(f, "%lu", &id) != 1) id = 0; fclose(f); }
#else
    if (R_SUCCEEDED(psInit())) {
        if (R_FAILED(PS_GetDeviceId(&id))) id = 0;
        psExit();
    }
#endif
    if (!id) return;
    snprintf(text, sizeof(text), "Resume console %08lX", id);
    hmacSha256((const u8 *)acct, strlen(acct), text, strlen(text), h);
    for (int i = 0; i < 4000; i++) {
        hmacSha256((const u8 *)acct, strlen(acct), h, sizeof(h), next);
        memcpy(h, next, sizeof(h));
    }
    toHex(h, 8, g_hw);
    snprintf(done, sizeof(done), "%s", acct);
}

static void sendHw(SsSession *s, const SsConfig *cfg)
{
    char key[24];
    int status;
    findHw(cfg->acct);
    snprintf(key, sizeof(key), "d %s ", cfg->device);
    const char *p = strstr(g_overview, key), *nl = p ? strchr(p, '\n') : NULL, *q = p && g_hw[0] ? strstr(p, g_hw) : NULL;
    if (!nl || !g_hw[0] || (q && q < nl)) return;
    talk(s, "/v1/hw", g_hw, 16, &status); // an older server doesn't know about this: it can wait
}

static SsResult overview(SsSession *s, Job *j)
{
    char path[40];
    SsResult r = talk(s, "/v1/library", j->library, strlen(j->library), &j->status);
    if (r != SS_OK) return r;
    s_reply = g_overview;
    s_cap = sizeof(g_overview);
    // The dates come back in this console's time, whatever it is.
    snprintf(path, sizeof(path), "/v1/overview?now=%lu", localNow());
    r = talk(s, path, NULL, 0, &j->status);
    s_reply = s_small;
    s_cap = sizeof(s_small);
    if (r != SS_OK) return r;
    if (j->status != 200) return SS_ERR_SERVER;
    g_overviewLen = s_len;
    writeAtomic(SD(SS_CLOUD_FILE), g_overview, g_overviewLen);
    sendHw(s, &j->cfg);
    return SS_OK;
}

// ---- GitHub ----

char g_ghCode[16];
GhRepo g_ghRepos[GH_REPOS];
u32 g_ghRepoCount;

static SsResult findRepos(Job *j)
{
    j->status = 200;
    return ghRepos(g_ghRepos, GH_REPOS, &g_ghRepoCount);
}

// Asks for a code and waits until it is typed on the web. status: 200, 403 (user said no) or 408.
static SsResult ghLogin(Job *j)
{
    static GhLogin l;
    GhAnswer a = GH_WAIT;
    g_ghRepoCount = 0;
    SsResult r = ghLoginStart(j->on ? GH_OAUTH : GH_CLIENT, j->on ? "repo" : NULL, &l);
    if (r != SS_OK) return r;
    snprintf(g_ghCode, sizeof(g_ghCode), "%s", l.user);
    u64 end = osGetTime() + l.expires * 1000ULL;
    int lost = 0;
    while (a == GH_WAIT && osGetTime() < end) {
        for (u32 i = 0; i < l.interval * 10 && !s_cancel; i++) svcSleepThread(100 * 1000 * 1000LL);
        if (s_cancel) return SS_CANCELLED;
        r = ghLoginPoll(&l, &a);
        // A one-off drop while the user reaches for the phone is no reason to start over.
        if (r == SS_ERR_NET && ++lost < 6) continue;
        if (r != SS_OK) return r;
        lost = 0;
    }
    if (a != GH_YES) { j->status = a == GH_DENIED ? 403 : 408; return SS_OK; }
    if (!j->on) return findRepos(j);
    r = ghAuto(j->cfg.repo, &g_ghRepos[0], &j->status);
    g_ghRepoCount = r == SS_OK && j->status == 200;
    return r;
}

static SsResult work(Job *j)
{
    SsSession s;
    char path[80], tid[17];
    if (j->kind == JOB_PAIR) return ssPair(j->addr, j->code, j->name, &j->cfg);
    if (j->kind == JOB_GHLOGIN) return ghLogin(j);
    if (j->kind == JOB_GHREPOS) return findRepos(j);
    if (j->kind == JOB_UPLOOK) return updateLook(&j->status);
    if (j->kind == JOB_UPGET) return updateGet(&j->status);
    if (j->kind == JOB_LUMA) {
        bool same;
        SsResult r = lumaCheckThis(&same, &j->status);
        j->on = same;
        return r;
    }
    if (j->kind == JOB_REPORT) return reportSend(&j->cfg, j->addr, j->why, &j->status, &j->made);
    if (j->kind == JOB_GHJOIN) {
        SsConfig old = j->cfg;
        return ghJoin(&j->repo, j->name, old.repo[0] ? &old : NULL, &j->cfg);
    }
    ssFormatTid(j->tid, tid);
    SsResult r = ssHello(&s, &j->cfg);
    if (r != SS_OK) return r;
    switch (j->kind) {
    case JOB_TEST: {
        const char *p = s_small;
        r = call(&s, "GET", "/v1/whoami", &j->status);
        if (r == SS_OK && j->status == 200 && !ssDeviceName(&p, s_reply + s_len, j->user)) r = SS_ERR_PROTO;
        return r;
    }
    case JOB_OVERVIEW: {
        SsResult r = overview(&s, j);
        if (r == SS_OK) gamesReadStates();
        return r;
    }
    case JOB_ICONS: return syncIcons(&s, j);
    case JOB_ME: {
        char body[100], hex[50];
        toHex((const uint8_t *)j->name, strlen(j->name), hex);
        snprintf(body, sizeof(body), "%s %s", hex, j->design);
        return talk(&s, "/v1/me", body, strlen(body), &j->status);
    }
    case JOB_ADOPT: return talk(&s, "/v1/adopt", j->name, strlen(j->name), &j->status);
    case JOB_REMOVE: return talk(&s, "/v1/remove", j->name, strlen(j->name), &j->status);
    case JOB_RESTORE:
        snprintf(path, sizeof(path), "/v1/restore/%s/%lu?parent=%lu", tid, j->version, j->parent);
        r = call(&s, "POST", path, &j->status);
        if (r == SS_OK && j->status == 200) j->made = strtoul(s_reply, NULL, 10);
        return r;
    case JOB_PIN:
        snprintf(path, sizeof(path), "/v1/pin/%s/%lu?on=%lu", tid, j->version, j->on);
        r = call(&s, "POST", path, &j->status);
        if (r != SS_OK || j->status != 200) return r;
        return getHistory(&s, tid, &j->status);
    default:
        return getHistory(&s, tid, &j->status);
    }
}

// ---- Wi-Fi ----
//
// With an application open the console may be offline even if the HOME menu says there is
// internet: the menu connects on its own. Here we ask for it, and keep it open for as long
// as the app runs, which also helps the modules.

static bool s_ac;
static u32 s_status, s_wifi, s_acError;
static Result s_acResult;

static bool goOnline(void)
{
    acuConfig cfg;
    Handle done = 0;
    s_status = s_wifi = s_acError = 0;
    s_acResult = 0;
    if (s_ac) {
        ACU_GetStatus(&s_status);
        if (R_SUCCEEDED(ACU_GetWifiStatus(&s_wifi)) && s_wifi) return true;
        acExit(); // lost: new session, and ask for it again
        s_ac = false;
    }
    s_acResult = acInit();
    if (R_FAILED(s_acResult)) return false;
    s_ac = true; // ask even if already connected: otherwise the console may drop it
    memset(&cfg, 0, sizeof(cfg));
    s_acResult = ACU_CreateDefaultConfig(&cfg);
    if (R_FAILED(s_acResult)) return false;
    ACU_SetNetworkArea(&cfg, 2);
    ACU_SetAllowApType(&cfg, (u8)AC_AP_TYPE_ALL);
    ACU_SetRequestEulaVersion(&cfg);
    svcCreateEvent(&done, RESET_ONESHOT);
    s_acResult = ACU_ConnectAsync(&cfg, done);
    if (R_SUCCEEDED(s_acResult)) {
        s_acResult = svcWaitSynchronization(done, 25 * 1000 * 1000 * 1000LL);
        ACU_GetLastErrorCode(&s_acError);
    }
    svcCloseHandle(done);
    ACU_GetStatus(&s_status);
    bool ok = R_SUCCEEDED(ACU_GetWifiStatus(&s_wifi)) && s_wifi;
    if (!ok) { acExit(); s_ac = false; } // next attempt, from scratch
    return ok;
}

void netRelease(void)
{
    if (s_ac) acExit();
    s_ac = false;
}

// What a page that always gives an empty 204 replies: anything else is the
// login page of a public Wi-Fi.
static int plainWeb(char *step, size_t cap)
{
    static const char host[] = "connectivitycheck.gstatic.com";
    char b[256];
    u32 got = 0;
    int n = snprintf(b, sizeof(b), "GET /generate_204 HTTP/1.1\r\nHost: %s\r\nConnection: close\r\n\r\n", host), code = 0;
    if (netOpen(host, 80, NET_PLAIN) == SS_OK && netSend(b, n) == SS_OK && netRecv(b, sizeof(b) - 1, &got) == SS_OK) {
        b[got] = '\0';
        if (sscanf(b, "HTTP/1.%*d %d", &code) != 1) code = 0;
    }
    snprintf(step, cap, "%s", netFailed());
    netClose();
    return code;
}

// Why it did not work, in one sentence, with the details in red.txt.
static void explain(Job *j)
{
    char step[48], web[48] = "";
    int code = 0;
    snprintf(step, sizeof(step), "%s", netFailed());
    ssClose();
    if (j->result == SS_OFFLINE)
        snprintf(j->why, sizeof(j->why), T("la consola no se conecta a la red wifi (estado %lu, error %lu). Prueba la conexión en Configuración de la consola"),
                 s_status, s_acError);
    else {
        bool gh = j->cfg.repo[0] || j->kind >= JOB_GHLOGIN, clock = gh && netClockWrong();
        code = plainWeb(web, sizeof(web));
        if (clock) snprintf(j->why, sizeof(j->why), T("no se puede comprobar que sea GitHub: su certificado no es válido para la fecha de hoy. Comprueba si hay una versión nueva de Resume"));
        else if (code == 204 && gh) snprintf(j->why, sizeof(j->why), T("hay internet, pero GitHub no responde (%s)"), step[0] ? step : T("se ha interrumpido"));
        else if (code == 204 && step[0]) snprintf(j->why, sizeof(j->why), T("hay internet, pero tu servidor no responde (%s). Comprueba si la dirección ha cambiado"), step);
        else if (code == 204) snprintf(j->why, sizeof(j->why), T("hay internet, pero la conexión con tu servidor se ha cortado"));
        else if (code) snprintf(j->why, sizeof(j->why), T("esta red wifi no da acceso a internet: seguramente pide iniciar sesión en una página web"));
        else snprintf(j->why, sizeof(j->why), T("hay wifi, pero no hay internet (%s)"), web[0] ? web : step);
    }
    FILE *f = netLog();
    if (!f) return;
    fprintf(f, "hora %lu trabajo %d resultado %d | ac: estado %lu wifi %lu error %lu res %08lX | ip %08lX | servidor %s:%u tls %d: %s | web: %d %s\n",
            localNow(), j->kind, j->result, s_status, s_wifi, s_acError, (u32)s_acResult, (u32)gethostid(), j->cfg.host, j->cfg.port, j->cfg.tls,
            step, code, web);
    fclose(f);
}

static void run(void *arg)
{
    (void)arg;
    srvSetBlockingPolicy(true); // if a service is missing, fail instead of waiting
#ifdef SS_EMU // Fake GitHub on the PC: "port"
    FILE *fake = fopen("sdmc:/github.txt", "r");
    int port;
    if (fake && fscanf(fake, "%d", &port) == 1) { g_ghApi = g_ghWeb = "127.0.0.1"; g_ghPort = (u16)port; g_ghKind = NET_PLAIN; }
    if (fake) fclose(fake);
#endif
    u32 *soc = memalign(0x1000, SOC_SIZE);
    s_job.why[0] = '\0';
    bool online = goOnline();
    if (soc && R_SUCCEEDED(socInit(soc, SOC_SIZE))) {
        s_job.result = !online ? SS_OFFLINE : s_job.kind == JOB_CLOCK ? SS_OK : work(&s_job);
        if ((s_job.result == SS_OFFLINE || s_job.result == SS_ERR_NET) && (s_job.kind != JOB_UPLOOK || s_job.on) && s_job.kind != JOB_ICONS) explain(&s_job);
        ssClose();
        socExit();
    } else s_job.result = SS_OFFLINE;
    free(soc);
    free(s_job.library);
    s_job.library = NULL;
    s_done = true;
}

bool jobStart(const Job *j)
{
    s32 prio = 0x30;
    if (s_thread) return false;
    s_job = *j;
    s_done = s_cancel = false;
    g_ghCode[0] = '\0';
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    s_thread = threadCreate(run, NULL, 0x8000, prio + 1, -2, false);
    return s_thread != NULL;
}

bool jobRunning(void) { return s_thread != NULL; }
void jobCancel(void) { s_cancel = true; }

void jobWait(void)
{
    if (!s_thread) return;
    threadJoin(s_thread, U64_MAX);
    threadFree(s_thread);
    s_thread = NULL;
}

bool jobFinished(Job *out)
{
    if (!s_thread || !s_done) return false;
    jobWait();
    *out = s_job;
    return true;
}
