#include "cloud.h"
#include "ghapp.h"
#include <malloc.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "pack.h"
#include "games.h"
#include "net.h"
#include "plat.h"
#include "sha256.h"
#include "ui.h"

#define SOC_SIZE 0x100000

SaveVersion g_history[HISTORY_MAX];
u32 g_historyCount;

static Job s_job;
static Thread s_thread;
static volatile bool s_done;
static char s_small[16384];
char g_overview[192 * 1024];
u32 g_overviewLen;
// Donde va a parar la respuesta en curso.
static char *s_reply = s_small;
static u32 s_len, s_cap = sizeof(s_small);

// Lo que piden common/proto.c y common/net.c.
uint8_t g_io[16384];
static volatile bool s_cancel;
bool plCancelled(void) { return s_cancel; }
void plServerAlive(void) {}

// Ficheros: solo los usa common/github.c para el permiso. Rutas sin "sdmc:".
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
    remove(b); // en la SD, rename no sustituye
    return rename(a, b) == 0;
}
void plLog(const char *fmt, ...)
{
    FILE *f = sdOpen(SS_DIR "/red.txt", "a");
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
    snprintf(path, sizeof(path), "/v1/history/%s", tid);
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

// ---- Iconos: los de aqui que el servidor no tiene, y los de juegos de otras consolas ----

#define REC (8 + ICON_BYTES)
#define UP_BATCH 14
#define DOWN_BATCH 30

static bool sendIcons(SsSession *s, const u8 *buf, u32 n)
{
    int status;
    return n == 0 || (talk(s, "/v1/icons", (const char *)buf, n * REC, &status) == SS_OK && status == 200);
}

static bool fetchIcons(SsSession *s, const char *tids, u8 *buf)
{
    int status;
    char path[80];
    if (!tids[0]) return true;
    s_reply = (char *)buf;
    s_cap = DOWN_BATCH * REC + 1;
    SsResult r = talk(s, "/v1/icons/get", tids, strlen(tids), &status);
    s_reply = s_small;
    s_cap = sizeof(s_small);
    if (r != SS_OK || status != 200) return false;
    for (u32 i = 0; i + REC <= s_len; i += REC) {
        u64 tid;
        memcpy(&tid, buf + i, 8);
        ssGamePath(path, sizeof(path), SD(SS_ICON_DIR), tid, ".bin");
        writeAtomic(path, buf + i + 8, ICON_BYTES);
    }
    return true;
}

static void syncIcons(SsSession *s, const char *library)
{
    static char ask[DOWN_BATCH * 17 + 1];
    u8 *buf = malloc(DOWN_BATCH * REC + 1);
    u32 up = 0, down = 0;
    bool ok = buf != NULL;
    ask[0] = '\0';
    for (const char *p = g_overview; ok && p && *p; p = strchr(p, '\n'), p = p ? p + 1 : NULL) {
        char tid[17];
        u64 id;
        if (p[0] != 'g' || strlen(p) < 24) continue; // "g TID marcado icono ..."
        memcpy(tid, p + 2, 16);
        tid[16] = '\0';
        bool has = p[21] == '1', mine = strstr(library, tid) != NULL;
        if (!ssParseTid(tid, 16, &id)) continue;
        if (!has && mine) {
            memcpy(buf + up * REC, &id, 8);
            if (readIcon(id, (u16 *)(buf + up * REC + 8)) && ++up == UP_BATCH) { ok = sendIcons(s, buf, up); up = 0; }
        }
    }
    if (ok) ok = sendIcons(s, buf, up);
    for (const char *p = g_overview; ok && p && *p; p = strchr(p, '\n'), p = p ? p + 1 : NULL) {
        char tid[17], path[80];
        u64 id;
        FILE *f;
        if (p[0] != 'g' || strlen(p) < 24 || p[21] != '1') continue;
        memcpy(tid, p + 2, 16);
        tid[16] = '\0';
        if (!ssParseTid(tid, 16, &id) || strstr(library, tid)) continue;
        ssGamePath(path, sizeof(path), SD(SS_ICON_DIR), id, ".bin");
        if ((f = fopen(path, "rb"))) { fclose(f); continue; }
        strcat(strcat(ask, tid), " ");
        if (++down == DOWN_BATCH) { ok = fetchIcons(s, ask, buf); down = 0; ask[0] = '\0'; }
    }
    if (ok) fetchIcons(s, ask, buf);
    free(buf);
}

static SsResult overview(SsSession *s, Job *j)
{
    SsResult r = talk(s, "/v1/library", j->library, strlen(j->library), &j->status);
    if (r != SS_OK) return r;
    s_reply = g_overview;
    s_cap = sizeof(g_overview);
    r = talk(s, "/v1/overview", NULL, 0, &j->status);
    s_reply = s_small;
    s_cap = sizeof(s_small);
    if (r != SS_OK) return r;
    if (j->status != 200) return SS_ERR_SERVER;
    g_overviewLen = s_len;
    writeAtomic(SD(SS_CLOUD_FILE), g_overview, g_overviewLen);
    syncIcons(s, j->library); // si falla, solo se ven peor: ya se hara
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

// Pide un codigo y espera a que se escriba en la web. status: 200, 403 (ha dicho que no) o 408.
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
        // Un corte suelto mientras se busca el movil no es motivo para empezar de nuevo.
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
    case JOB_OVERVIEW: return overview(&s, j);
    case JOB_ME: {
        char body[100], hex[50];
        toHex((const uint8_t *)j->name, strlen(j->name), hex);
        snprintf(body, sizeof(body), "%s %s", hex, j->design);
        return talk(&s, "/v1/me", body, strlen(body), &j->status);
    }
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

// ---- La wifi ----
//
// Con una aplicacion abierta la consola puede no estar conectada aunque el menu HOME diga
// que hay internet: el menu se conecta por su cuenta. Aqui se pide, y se mantiene abierta
// mientras dure la app; asi le sirve tambien a los modulos.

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
        acExit(); // se ha perdido: otra sesion y a pedirla de nuevo
        s_ac = false;
    }
    s_acResult = acInit();
    if (R_FAILED(s_acResult)) return false;
    s_ac = true; // aunque ya este conectada se pide igual: si no, la consola puede soltarla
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
    if (!ok) { acExit(); s_ac = false; } // el proximo intento, de cero
    return ok;
}

void netRelease(void)
{
    if (s_ac) acExit();
    s_ac = false;
}

// Que contesta una pagina que siempre da 204 y nada mas: si da otra cosa, es la de
// entrada de una wifi publica.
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

// Por que no ha ido, en una frase, y con detalle en red.txt.
static void explain(Job *j)
{
    char step[48], web[48] = "";
    int code = 0;
    snprintf(step, sizeof(step), "%s", netFailed());
    ssClose();
    if (j->result == SS_OFFLINE)
        snprintf(j->why, sizeof(j->why), "la consola no se conecta a la wifi (estado %lu, error %lu). Prueba la conexión en Configuración de la consola",
                 s_status, s_acError);
    else {
        bool gh = j->cfg.repo[0] || j->kind >= JOB_GHLOGIN, clock = gh && netClockWrong();
        code = plainWeb(web, sizeof(web));
        if (clock) snprintf(j->why, sizeof(j->why), "la fecha de la consola está mal, y así no se puede comprobar que esto es GitHub. Ponla en hora en Ajustes, Reloj");
        else if (code == 204 && gh) snprintf(j->why, sizeof(j->why), "hay internet, pero GitHub no responde (%s)", step[0] ? step : "se ha cortado");
        else if (code == 204 && step[0]) snprintf(j->why, sizeof(j->why), "hay internet, pero tu servidor no responde (%s). Mira si la dirección ha cambiado", step);
        else if (code == 204) snprintf(j->why, sizeof(j->why), "hay internet, pero la conexión con tu servidor se ha cortado");
        else if (code) snprintf(j->why, sizeof(j->why), "esta wifi no deja salir a internet: seguramente pide entrar por una página web");
        else snprintf(j->why, sizeof(j->why), "hay wifi pero no hay internet (%s)", web[0] ? web : step);
    }
    FILE *f = fopen(SD(SS_DIR "/red.txt"), "a");
    if (!f) return;
    fprintf(f, "hora %lu trabajo %d resultado %d | ac: estado %lu wifi %lu error %lu res %08lX | ip %08lX | servidor %s:%u tls %d: %s | web: %d %s\n",
            localNow(), j->kind, j->result, s_status, s_wifi, s_acError, (u32)s_acResult, (u32)gethostid(), j->cfg.host, j->cfg.port, j->cfg.tls,
            step, code, web);
    fclose(f);
}

static void run(void *arg)
{
    (void)arg;
    srvSetBlockingPolicy(true); // si un servicio no esta, fallar en vez de esperar
#ifdef SS_EMU // GitHub de mentira en el PC: "puerto"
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
        if (s_job.result == SS_OFFLINE || s_job.result == SS_ERR_NET) explain(&s_job);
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
