// Resume - app. Here: what can be done on each screen. The drawing is in
// screens.c; the rest, in games, cloud, module and ui.
#include "music.h"
#include "sound.h"
#include "luma_versions.h"
#include "app.h"
#include "ghapp.h"
#include "icondb.h"
#include <stdarg.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

App g_app = {.city = -1};
const Row *g_rowsView;
static Row s_rows[MAX_ROWS];
// Writing to the SD card takes a moment: a switch moves first, and then does its job (endFlip).
static Row s_flip;
static u64 s_flipAt;
static bool s_flipping;

static u64 s_moveAt, s_speedAt, s_stopAt; // when it last moved, when its speed was last measured, and when it was cancelled
static u32 s_said;       // colour of what has been said in this frame, 0 if nothing: it is also heard
static bool s_askWho;    // the next look at the account decides whether this console is new
static char s_who[17];   // the console it was
static bool s_recovered; // the first pass after recovering: say what came back
static u32 s_pick;                 // version chosen in the history
static SsConfig s_newCfg;          // new address, not saved yet
static Job s_queued;               // waiting for the one in the background to finish
static const char *s_queuedText;
static bool s_firstLook = true;    // the account's first response: time to show the news
static bool s_offerAuto;
static u32 s_clockWait;            // frames to wait for the clock
static bool s_lookUp = true;       // on opening, once: is there a new version?
static bool s_quit;
static bool s_panned;              // in this frame, the cursor has been moved by a list going with the finger
static bool s_looking;             // the running job is one that can wait: another one stops it
static bool s_icons;               // there are icons to send or to bring
static bool s_iconsAsk;            // find it out, once those on the SD card have been read
static Job s_pair;                 // new server: address and code, only the name is missing
#define STILL_MS 20000             // with nothing moving for this long, the user is told
#define STOP_MS  12000             // and after cancelling, the module isn't waited for any longer than this

void say(u32 color, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_app.status, sizeof(g_app.status), fmt, ap);
    va_end(ap);
    g_app.statusColor = color;
    s_said = color;
}

static void askUser(const char *title, const char *ok, void (*run)(void), const char *fmt, ...) __attribute__((format(printf, 4, 5)));
static void askUser(const char *title, const char *ok, void (*run)(void), const char *fmt, ...)
{
    Ask *a = &g_app.ask;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(a->text, sizeof(a->text), fmt, ap);
    va_end(ap);
    snprintf(a->title, sizeof(a->title), "%s", title);
    a->ok = ok;
    a->no = NULL;
    a->run = run;
    a->open = true;
    a->yes = false;
}

u32 sectionStart(void) { return g_app.homebrew ? g_official : 0; }
u32 sectionCount(void) { return g_app.homebrew ? g_count - g_official : g_official; }
Title *cur(void) { return g_app.cursor - sectionStart() < sectionCount() ? &g_titles[g_app.cursor] : NULL; }
static void selectTitle(u32 i) { g_app.cursor = i; g_app.homebrew = i >= g_official; }
static void openSection(bool homebrew)
{
    if (homebrew == g_app.homebrew) return;
    g_app.homebrew = homebrew;
    g_app.pan.on = false;
    g_app.cursor = sectionStart();
    g_app.gridTop = 0;
    g_app.status[0] = '\0';
}
static void go(Screen s)
{
    g_app.screen = s;
    g_app.row = g_app.rowTop = 0;
    g_app.status[0] = '\0';
    if (s == S_NEWS) g_app.newsSeen = true;
    if (s != S_SCAN) scanStop();
    // On a conflict, the cursor starts on the recommended one.
    if (s == S_GAME && cur() && gamesChosen(cur()) && ssIsConflict(cur()->st.status) && gamesNewest(cur()) == KEEP_LOCAL) g_app.row = 1;
}
bool onlyOne(void) { return g_deviceCount < 2; }
int myDesign(void) { return g_me >= 0 ? g_devices[g_me].design : -1; }

// ---- Server ----

static const char *whyNot(const Job *j) { return j->why[0] ? j->why : T(ssResultText(j->result)); }

static void runJob(const Job *j, const char *busy)
{
    if (jobRunning()) {
        s_queued = *j;
        s_queuedText = busy;
        if (s_looking) jobCancel(); // icons and looking for new versions can wait
    }
    else if (!jobStart(j)) { say(COL_BAD, T("No hay memoria suficiente para conectar.")); free(j->library); return; }
    else s_looking = (j->kind == JOB_UPLOOK && !j->on) || j->kind == JOB_ICONS;
    g_app.busy = busy; // NULL: in the background, the app can still be used
}

// ---- Reporting a problem ----

static const char *modelName(void);
static void aboutText(char *out, size_t cap) { snprintf(out, cap, "Resume %s, %s", VERSION, modelName()); }

static void sendReport(void)
{
    Job j = {.kind = JOB_REPORT, .cfg = g_cfg};
    aboutText(j.addr, sizeof(j.addr));
    lumaPlugins(j.why, sizeof(j.why));
    runJob(&j, T("Enviando el informe..."));
}

static void reportByHand(void)
{
    askUser(T("Informar de un error"), T("Entendido"), NULL,
            T("Desde el teléfono o el PC, abre un informe (issue) en github.com/%s y adjunta el archivo /3ds/SaveSync/log.txt de la SD. Solo ese: los demás contienen el acceso a tu cuenta."), APP_REPO);
}

static void askSend(void)
{
    if (!g_paired || !g_cfg.repo[0]) { reportByHand(); return; }
    askUser(T("Informar de un error"), T("Enviar"), sendReport,
            T("Se publica en GitHub, con tu usuario, y cualquiera puede verlo: los errores, el modelo, los nombres de tus consolas y qué juegos sincronizas. No incluye partidas ni el acceso a tu cuenta."));
}

// Plugins get into every game: when the console freezes or goes slow they are often to blame, and easily forgotten.
static void askReport(void)
{
    char which[200];
    if (!lumaPlugins(which, sizeof(which))) { askSend(); return; }
    askUser(T("Tienes plugins de Luma"), T("Continuar"), askSend,
            T("Están activados y se cargan con los juegos. Si la consola se cuelga o va lenta, prueba antes sin ellos: pulsa L + abajo + SELECT y desactiva el Plugin Loader."));
}

// Without internet or without access to the account it could not be sent, and the user can fix that.
static bool worthReporting(SsResult r) { return r == SS_ERR_SERVER || r == SS_ERR_PROTO || r == SS_ERR_IO || r == SS_ERR_SAVE; }

static void offerReport(SsResult r)
{
    askUser(T("No terminó"), T("Informar"), askReport, T("Se ha producido un error: %s.\n\nSi se repite, puedes enviar un informe para que se corrija."), T(ssResultText(r)));
}

static void reportDone(const Job *j)
{
    if (j->result != SS_OK) say(COL_BAD, T("No se pudo enviar: %s."), whyNot(j));
    else if (j->status != 201) reportByHand(); // the access is only for one repository, or GitHub doesn't take it
    else askUser(T("Enviado"), T("Entendido"), NULL, T("Gracias. Es el informe %lu de github.com/%s. Si quieres explicar qué pasó, escríbelo ahí."), j->made, APP_REPO);
}

static void startJob(JobKind kind, const char *busy, u32 version)
{
    Job j = {.kind = kind, .cfg = g_cfg, .version = version};
    if (cur()) j.tid = cur()->id;
    if (g_historyCount) j.parent = g_history[0].version;
    runJob(&j, busy);
}

static void refreshAccount(const char *busy)
{
    if (!g_paired || (jobRunning() && !busy && !s_looking)) return;
    Job j = {.kind = JOB_OVERVIEW, .cfg = g_cfg, .library = gamesLibrary()};
    if (j.library) runJob(&j, busy);
}

// In the background: the list can already be used, and each icon shows up when it arrives.
static void syncIcons(void)
{
    Job j = {.kind = JOB_ICONS, .cfg = g_cfg, .library = gamesLibrary()};
    s_icons = false;
    if (g_paired && j.library) runJob(&j, NULL);
    else free(j.library);
}

static bool typeText(const char *hint, const char *initial, char *out, size_t cap)
{
    SwkbdState kb;
    swkbdInit(&kb, SWKBD_TYPE_WESTERN, 2, (int)cap - 1);
    swkbdSetHintText(&kb, hint);
    swkbdSetInitialText(&kb, initial);
    swkbdSetValidation(&kb, SWKBD_NOTEMPTY_NOTBLANK, 0, 0);
    return swkbdInputText(&kb, out, cap) == SWKBD_BUTTON_CONFIRM;
}

static const char *modelName(void)
{
    static const char *const models[] = {"3DS", "3DS XL", "New 3DS", "2DS", "New 3DS XL", "New 2DS XL"};
    return models[g_app.model];
}

// The model, with a number if the account already has another one called that.
static void defaultName(char *out, size_t cap)
{
    snprintf(out, cap, "%s", modelName());
    for (u32 n = 2, i = 0; i < g_deviceCount; i++) {
        if ((int)i == g_me || strcasecmp(g_devices[i].name, out) != 0) continue;
        snprintf(out, cap, "%s %lu", modelName(), n++);
        i = (u32)-1; // that one may be taken too
    }
}

// Before naming a console: does the account already know it?
static void lookAccount(void)
{
    s_askWho = true;
    refreshAccount(T("Consultando tu cuenta..."));
}

static void pairNow(void);

// ---- Which server: with the QR code from its web page or by typing ----

static void saveAddress(void)
{
    if (!configSave(&s_newCfg)) { say(COL_BAD, T("No se pudo guardar en la SD.")); return; }
    configLoad();
    moduleReload();
    s_pair.addr[0] = '\0'; // still the same console: no need to pair
    if (g_app.setup) lookAccount(); else go(S_SETTINGS);
    say(COL_OK, T("Servidor guardado."));
}

static void needCode(void)
{
    if (!s_pair.code[0] && !typeText(T("Código que muestra la web del servidor"), "", s_pair.code, sizeof(s_pair.code))) return;
    pairNow();
}

// With the address in s_pair.addr. If the console is already paired, first check whether it
// is the same server somewhere else (from the home network to the tunnel): then no code is needed.
static void useServer(void)
{
    SsConfig c;
    if (!ssParseAddress(s_pair.addr, &c)) { say(COL_BAD, T("Esa dirección no es válida.")); return; }
    if (!g_paired) { needCode(); return; }
    s_newCfg = g_cfg;
    ssParseAddress(s_pair.addr, &s_newCfg);
    Job j = {.kind = JOB_TEST, .cfg = s_newCfg, .on = 1}; // on: it is a new address
    runJob(&j, T("Probando el servidor..."));
}

static void typeServer(bool newPair)
{
    char addr[96] = "", text[96];
    if (g_paired) ssFormatAddress(&g_cfg, addr, sizeof(addr));
    if (!typeText(T("Dirección, p. ej. saves.midominio.com"), addr, text, sizeof(text))) return;
    memset(&s_pair, 0, sizeof(s_pair));
    strcpy(s_pair.addr, text);
    SsConfig c;
    if (newPair && ssParseAddress(text, &c)) needCode(); else useServer();
}

// ---- GitHub: a code typed on the phone, and a repository ----

static void openGithub(bool all)
{
    memset(&s_pair, 0, sizeof(s_pair));
    Job j = {.kind = JOB_GHLOGIN, .on = all};
    if (g_paired) j.cfg = g_cfg;
    if (jobRunning()) { say(COL_WARN, T("Espera un momento a que termine lo anterior.")); return; }
    go(S_GHCODE);
    runJob(&j, NULL); // the screen stays alive: the user must be able to read the code and go back
}

static void joinRepo(void)
{
    s_pair.kind = JOB_GHJOIN;
    s_pair.cfg = g_cfg;
    if (!g_paired) s_pair.cfg.repo[0] = '\0';
    runJob(&s_pair, T("Preparando el repositorio..."));
}

static void pickRepo(const GhRepo *r)
{
    if (!r->closed) { say(COL_WARN, T("Ese repositorio es público y cualquiera podría ver tus partidas. Hazlo privado en GitHub o usa otro.")); return; }
    s_pair.repo = *r;
    strcpy(s_pair.addr, "github");
    pairNow();
}

static void reposDone(const Job *j)
{
    u32 good = 0, which = 0;
    if (j->result == SS_CANCELLED) return;
    if (j->result != SS_OK || j->status != 200) {
        go(S_SERVER);
        if (j->result != SS_OK) say(COL_BAD, T("No se pudo iniciar sesión en GitHub: %s."), whyNot(j));
        else if (j->status == 301) say(COL_WARN, T("El repositorio ha cambiado de nombre. Vuelve a ponerle el anterior."));
        else if (j->status == 403) say(COL_WARN, T("Has rechazado el acceso en GitHub. Si ha sido sin querer, inténtalo de nuevo."));
        else say(COL_WARN, T("El código ha caducado sin usarse. Pide otro."));
        return;
    }
    if (j->kind == JOB_GHLOGIN && j->on) {
        if (!g_ghRepos[0].closed) go(S_SERVER);
        pickRepo(&g_ghRepos[0]);
        return;
    }
    for (u32 i = 0; i < g_ghRepoCount; i++) if (g_ghRepos[i].closed) { good++; which = i; }
    if (good == 1 && g_ghRepoCount == 1) { pickRepo(&g_ghRepos[which]); return; }
    u32 row = g_app.screen == S_GHREPO ? g_app.row : 0;
    go(S_GHREPO);
    g_app.row = row;
    if (j->kind == JOB_GHREPOS && !good) say(COL_WARN, T("Todavía no hay ningún repositorio privado con permiso."));
}

static void openScan(void)
{
    go(S_SCAN);
    if (scanStart()) { aptSetHomeAllowed(false); return; } // the camera can't cope with the app being suspended
    go(S_SERVER);
    say(COL_BAD, T("No hay memoria suficiente para la cámara. Escribe la dirección."));
}

static void closeScan(void)
{
    go(S_SERVER); // for the camera
    aptSetHomeAllowed(true);
}

// The web QR says "savesync:ADDRESS#CODE". A bare address works too.
static void pollScan(void)
{
    char text[400];
    if (g_app.screen != S_SCAN) return;
    if (scanError()) {
        Result r = scanError();
        closeScan();
        say(COL_BAD, T("La cámara no funciona (0x%08lX). Escribe la dirección."), (u32)r);
        return;
    }
    if (!scanGot(text, sizeof(text))) return;
    bool ours = strncmp(text, "savesync:", 9) == 0;
    char *addr = ours ? text + 9 : text, *code = strchr(addr, '#');
    if (code) *code++ = '\0';
    SsConfig c;
    if ((!ours && strncmp(text, "http", 4) != 0) || strlen(addr) >= sizeof(s_pair.addr) || !ssParseAddress(addr, &c)) {
        say(COL_WARN, T("Ese código no es de Resume. Usa el que aparece en la web de tu servidor."));
        return;
    }
    memset(&s_pair, 0, sizeof(s_pair));
    strcpy(s_pair.addr, addr);
    if (ours && code) snprintf(s_pair.code, sizeof(s_pair.code), "%s", code);
    closeScan();
    useServer();
}

// ---- Which console is this ----

static void openDesigns(void)
{
    static const u8 family[] = {0, 0, 1, 0, 1, 1}; // New or not
    int now = myDesign();
    bool here = g_app.screen == S_DESIGN; // only showing more: what has been typed stays
    go(S_DESIGN);
    // On pairing it got the plain model; now it is known whether another one has that name.
    if (!here && g_me >= 0 && !(g_app.setup && strcmp(g_devices[g_me].name, modelName()) == 0)) snprintf(g_app.name, sizeof(g_app.name), "%s", g_devices[g_me].name);
    else if (!here) defaultName(g_app.name, sizeof(g_app.name));
    // First this exact model, then the rest of its family and, if asked, all of them.
    g_app.designCount = 0;
    for (int pass = 0; pass < (g_app.allDesigns ? 3 : 2); pass++)
        for (int i = 0; i < DESIGN_COUNT; i++) {
            int m = g_designs[i].model, want = m == g_app.model ? 0 : family[m] == family[g_app.model] ? 1 : 2;
            if (want == pass) g_app.designs[g_app.designCount++] = (u8)i;
        }
    g_app.dcursor = g_app.dtop = 0;
    for (u32 i = 0; i < g_app.designCount; i++) if (g_app.designs[i] == now) g_app.dcursor = i;
}

static void saveDesign(void)
{
    Job j = {.kind = JOB_ME, .cfg = g_cfg, .design = g_designs[g_app.designs[g_app.dcursor]].slug};
    snprintf(j.name, sizeof(j.name), "%s", g_app.name);
    runJob(&j, T("Guardando..."));
}

// With a provisional name: the real one comes later, once it is clear whether the console is new.
static void pairNow(void)
{
    if (g_me >= 0) snprintf(s_pair.name, sizeof(s_pair.name), "%s", g_devices[g_me].name);
    else snprintf(s_pair.name, sizeof(s_pair.name), "%s", modelName());
    if (s_pair.repo.name[0]) { joinRepo(); return; }
    s_pair.kind = JOB_PAIR;
    runJob(&s_pair, T("Emparejando..."));
}

// ---- Is this console new, or one the account already had? ----

// The same hardware, if the account has seen it before.
static int sameConsole(void)
{
    int best = -1;
    for (int i = 0; g_hw[0] && i < (int)g_deviceCount; i++) {
        const Device *d = &g_devices[i], *b = &g_devices[best < 0 ? 0 : best];
        if (i == g_me || strcmp(d->hw, g_hw) != 0) continue;
        if (best < 0 || (d->design >= 0) > (b->design >= 0) || ((d->design >= 0) == (b->design >= 0) && d->seen > b->seen)) best = i;
    }
    return best;
}

static void whoIsIt(void)
{
    bool others = false;
    for (int i = 0; i < (int)g_deviceCount; i++) others |= i != g_me && !uiIsPc(g_devices[i].design);
    if ((g_me >= 0 && myDesign() >= 0) || !others) { openDesigns(); return; }
    g_app.match = sameConsole();
    go(S_WHO);
}

static void adopt(void)
{
    Job j = {.kind = JOB_ADOPT, .cfg = g_cfg};
    snprintf(j.name, sizeof(j.name), "%s", s_who);
    runJob(&j, T("Recuperando la consola..."));
}

static void pickWho(int device)
{
    const Device *d = &g_devices[device];
    snprintf(s_who, sizeof(s_who), "%s", d->id);
    if (device == g_app.match) { adopt(); return; }
    askUser(T("Es una que ya tenía"), T("Sí, es esta"), adopt,
            T("Esta consola pasa a ser \"%s\", con sus partidas. Si \"%s\" es otra que sigues usando, dejará de sincronizar."), d->name, d->name);
}

static void adopted(const Job *j)
{
    if (j->status == 404) { say(COL_BAD, T("Tu servidor tiene una versión anterior que no permite hacer esto. Actualízalo e inténtalo de nuevo.")); return; }
    if (j->status != 200) { say(COL_WARN, T("Esa consola ya no está en tu cuenta.")); lookAccount(); return; }
    g_app.recovering = true;
    writeAtomic(SD(SS_BACK_FILE), "1", 1);
    refreshAccount(T("Buscando tus partidas..."));
}

// ---- Syncing ----

static u32 s_movedAt, s_fin; // what it had moved at s_speedAt, and how many games it had finished
static u32 s_past;           // those with a lower id are behind

// From the module to what is drawn.
static void watchPass(void)
{
    ModNow n;
    u64 t = osGetTime();
    if (!moduleNow(&n)) return;
    bool first = !g_app.pass.known;
    if (first) { g_app.pass.known = true; s_fin = n.base; }
    bool other = n.tid != g_app.pass.tid || n.doing != g_app.pass.doing || n.moved < s_movedAt;
    if (first || other || n.moved != g_app.pass.moved || n.fin != s_fin) { s_moveAt = t; g_app.pass.stuck = false; }
    else if (t - s_moveAt > STILL_MS) g_app.pass.stuck = true;
    for (u32 i = n.fin - s_fin > 8 ? n.fin - 8 : s_fin; i != n.fin; i++) {
        u32 tid = n.last[i % 8].tid;
        Title *g = gamesFind(0x0004000000000000ULL | tid);
        if (tid >= s_past) s_past = tid + 1;
        if (g) g->st.status = (SsStatus)n.last[i % 8].status;
    }
    if (n.tid > s_past) s_past = n.tid;
    s_fin = n.fin;
    if (other) { s_speedAt = t; s_movedAt = n.moved < n.size ? n.moved : 0; }
    else if (t - s_speedAt >= 1000 && n.moved > s_movedAt) { // smoothed: over Wi-Fi it jumps a lot
        u32 now = (u32)((u64)(n.moved - s_movedAt) * 1000 / (t - s_speedAt));
        g_app.pass.speed = g_app.pass.speed ? (g_app.pass.speed * 2 + now) / 3 : now;
        s_speedAt = t;
        s_movedAt = n.moved;
    }
    g_app.pass.tid = n.tid;
    g_app.pass.doing = n.doing;
    g_app.pass.moved = n.moved < n.size ? n.moved : n.size;
    g_app.pass.size = n.size;
    // It goes by id (syncList in engine.c), and says nothing of the ones that had nothing to do: those behind are done.
    while (g_app.pass.done < g_app.pass.total && (u32)g_titles[g_app.pass.order[g_app.pass.done]].id < s_past)
        g_titles[g_app.pass.order[g_app.pass.done++]].pass = PASS_DONE;
}

// The bar goes after the real progress, one game after another, even when many are done at once.
static void movePass(void)
{
    u32 i = g_app.pass.done;
    float to = i;
    if (i < g_app.pass.total && g_app.pass.size && (u32)g_titles[g_app.pass.order[i]].id == g_app.pass.tid)
        to += 0.97f * g_app.pass.moved / g_app.pass.size;
    if (to <= g_app.pass.shown) return;
    uiEase(&g_app.pass.shown, to, 9);
    float least = g_app.pass.shown + 4 * uiFrame(); // without dawdling at the end of each one
    if (g_app.pass.shown < to) g_app.pass.shown = least < to ? least : to;
}

static int byId(const void *a, const void *b)
{
    u32 x = (u32)g_titles[*(const u16 *)a].id, y = (u32)g_titles[*(const u16 *)b].id;
    return x < y ? -1 : x > y;
}

// The user didn't want to wait the first time: those that haven't gone up yet are no longer uploaded on their own.
static void dropRest(void)
{
    int left = gamesDropOfficial();
    if (left < 0) { say(COL_BAD, T("No se pudo guardar la lista en la SD.")); return; }
    gamesLoadStates();
    gamesSort();
    selectTitle(0);
    moduleReload();
    say(COL_WARN, T("Cancelado. Juegos que se quedan marcados: %d. Los demás, márcalos con \uE002 cuando quieras."), left);
}

static void leaveSync(void);
static void stopSync(void)
{
    if (g_app.pass.stopping) return;
    if (!g_app.pass.known) { leaveSync(); return; } // it can't be told to stop
    moduleStop();
    g_app.pass.stopping = true;
    s_stopAt = osGetTime();
}

static void cancelSync(void);
static void holdCancel(u32 down, u32 held, touchPosition tp)
{
    static u32 key;  // what it is being held with
    static u64 last;
    u64 t = osGetTime();
    float secs = t - last < 100 ? (t - last) / 1000.0f : 0.1f;
    last = t;
    if (down & KEY_B) key = KEY_B;
    else if ((down & KEY_TOUCH) && tp.py >= NAV_Y) key = KEY_TOUCH;
    if (!(held & key) || g_app.ask.open || g_app.pass.stopping || g_app.pass.ending) key = 0;
    float to = g_app.pass.hold + (key ? secs / 0.9f : -secs / 0.35f);
    g_app.pass.hold = to < 0 ? 0 : to > 1 ? 1 : to;
    if (!key || to < 1) return;
    key = 0;
    cancelSync();
}

static void cancelSync(void)
{
    if (g_app.pass.stopping) return;
    if (!g_app.pass.first) { stopSync(); return; }
    askUser(T("¿Cancelar la primera subida?"), T("Parar"), stopSync,
            T("Se desactivará \"Todos los juegos oficiales\" y solo seguirán marcados los que ya se han subido.\n\nPuedes volver a activarlo en Ajustes cuando quieras."));
    g_app.ask.no = T("Seguir");
}

static void startSync(void)
{
    if (!g_paired) { say(COL_WARN, T("Primero elige dónde guardar las partidas, en Ajustes.")); return; }
    if (!moduleAsk(true)) { say(COL_BAD, T("Todavía no ha terminado lo anterior. Inténtalo en un momento.")); return; }
    g_app.syncing = true;
    memset(&g_app.pass, 0, sizeof(g_app.pass));
    g_app.pass.first = gamesAllOfficial() && access(SD(SS_FIRST_FILE), F_OK) == 0;
    for (u32 i = 0; i < g_count; i++) {
        Title *t = &g_titles[i];
        t->pass = !gamesChosen(t) || !t->installed || g_app.pass.total == SS_MAX_GAMES ? PASS_OUT : PASS_WAIT;
        t->pop = 0;
        if (t->pass) g_app.pass.order[g_app.pass.total++] = i;
    }
    qsort(g_app.pass.order, g_app.pass.total, sizeof(u16), byId);
    s_moveAt = s_speedAt = osGetTime();
    s_stopAt = s_movedAt = s_fin = s_past = 0;
    aptSetHomeAllowed(false); // while a save is being written its game can't be opened
    aptSetSleepAllowed(false); // nor does closing the lid cut it off: if it is still closed at the end, it goes to sleep then
    g_app.status[0] = '\0';
}

// Whether to update Luma or not: autostart only works with the versions there is a pm for.
static void setAuto(void);
static void lumaCheck(void)
{
    Job j = {.kind = JOB_LUMA};
    char last[16];
    lumaFit(j.name, last);
    runJob(&j, T("Comprobando tu Luma..."));
}

static void lumaChecked(const Job *j)
{
    if (j->result != SS_OK) say(COL_BAD, T("No se pudo comprobar: %s."), whyNot(j));
    else if (!j->on)
        askUser(T("Todavía no está disponible"), T("Entendido"), NULL,
                T("El arranque automático no es compatible con Luma %s.\n\nAvisa a @minepejpg en Twitter para que lo actualice. Mientras tanto, abre Resume y pulsa \uE003 para sincronizar."),
                j->name);
    else if (!lumaAccept()) say(COL_BAD, T("No se pudo escribir en la SD."));
    else askUser(T("Tu Luma es compatible"), T("Activar"), setAuto,
                 T("Luma %s no ha cambiado la parte que usa Resume desde la %s, así que el arranque automático funciona igual."), j->name, LUMA_NEWEST_TEXT);
}

static void lumaTalk(void)
{
    char v[16], last[16];
    switch (lumaFit(v, last)) {
    case LUMA_OLD:
        askUser(T("Actualiza Luma"), T("Entendido"), NULL,
                T("Tienes Luma %s. El arranque automático necesita la %s o una más nueva, hasta la %s.\n\nActualízala y vuelve aquí para activarlo."),
                v, LUMA_OLDEST_TEXT, LUMA_NEWEST_TEXT);
        break;
    case LUMA_NEW:
        askUser(T("Comprueba tu Luma"), T("Comprobar"), lumaCheck,
                T("Tienes Luma %s, más nueva que la última que conoce Resume, la %s.\n\nPuede comprobar en GitHub si el arranque automático también funciona con la tuya."),
                v, last);
        break;
    case LUMA_FITS:
        askUser(T("Tu Luma es compatible"), T("Entendido"), NULL,
                T("Tienes Luma %s. El arranque automático funciona hasta la %s: no instales una más nueva hasta que Resume sea compatible.\n\nSi lo haces, se desactivará solo."),
                v, last);
        break;
    case LUMA_NONE: say(COL_BAD, T("No se detecta Luma3DS.")); break;
    }
}

// Autostart stopped because Luma was updated to one that it doesn't work with: say it once for each version. It is
// what the user finds after updating: pm has opened Resume by itself.
static void lumaChanged(void)
{
    char v[16], last[16], told[16] = "";
    LumaFit fit = lumaFit(v, last);
    if (!pmAway() || (fit != LUMA_OLD && fit != LUMA_NEW)) return;
    FILE *f = fopen(SD(SS_LUMA_FILE), "r");
    if (f) { if (!fgets(told, sizeof(told), f)) told[0] = '\0'; fclose(f); }
    if (strcmp(told, v) == 0) return;
    writeAtomic(SD(SS_LUMA_FILE), v, strlen(v));
    if (fit == LUMA_OLD) { lumaTalk(); return; }
    askUser(T("Has cambiado de Luma"), T("Comprobar"), lumaCheck,
            T("Ahora tienes la %s y el arranque automático se ha desactivado.\n\nResume puede comprobar en GitHub si también funciona con la tuya."), v);
}

static void setAuto(void)
{
    char msg[400] = "", v[16], last[16];
    LumaFit fit = lumaFit(v, last);
    if (!g_autoOn && (fit == LUMA_OLD || fit == LUMA_NEW)) { lumaTalk(); return; }
    bool ok = moduleSetAuto(msg, sizeof(msg));
    say(ok ? COL_OK : COL_BAD, "%s", msg);
}

static void pollSync(void)
{
    static ModReply end;
    ModReply r;
    ModState st = modulePoll(&r);
    if (g_app.syncing) { watchPass(); movePass(); }
    if (st == MOD_DONE && r.sync && r.ok && r.result == SS_OK && g_app.syncing && g_app.pass.known && !g_app.pass.stopping) {
        end = r; // let it be seen getting to the end
        g_app.pass.ending = osGetTime();
        g_app.pass.tid = g_app.pass.size = 0;
        g_app.pass.stuck = false;
        g_app.pass.done = g_app.pass.total;
        if (g_app.ask.open && g_app.ask.run == stopSync) g_app.ask.open = false;
        gamesLoadSelection();
        gamesLoadStates();
        return;
    }
    if (g_app.syncing && g_app.pass.ending) {
        u64 t = osGetTime() - g_app.pass.ending;
        if (t < 800 || (t < 2000 && g_app.pass.shown < g_app.pass.total)) return;
        r = end;
        st = MOD_DONE;
    }
    if (g_app.syncing && g_app.pass.stopping && osGetTime() - s_stopAt > STOP_MS) { leaveSync(); return; }
    if (st != MOD_DONE && st != MOD_STUCK) return;
    if (st == MOD_DONE) moduleRefresh();
    if (!r.sync || !g_app.syncing) { // just starting it, or a pass that was left halfway
        if (r.sync) return;
        g_app.busy = NULL;
        say(r.ok ? COL_OK : COL_BAD, "%s", r.msg);
        return;
    }
    g_app.syncing = false;
    if (g_app.ask.open && g_app.ask.run == stopSync) g_app.ask.open = false;
    aptSetHomeAllowed(true);
    aptSetSleepAllowed(true);
    if (!g_app.pass.ending) { gamesLoadSelection(); gamesLoadStates(); }
    if (r.ok && g_app.pass.stopping && r.result != SS_OK) { // if it has ended anyway, it is told as usual
        if (g_app.pass.first) dropRest();
        else say(COL_WARN, T("Cancelado. No se pierde nada: lo que falta se subirá más tarde."));
        refreshAccount(NULL);
        return;
    }
    if (r.ok && r.result != SS_ERR_NET && r.result != SS_OFFLINE && r.result != SS_CANCELLED) remove(SD(SS_FIRST_FILE));
    u32 conflicts = 0, chosen = 0, none = 0, open = 0, back = 0, away = 0;
    for (u32 i = 0; i < g_count; i++) {
        const Title *t = &g_titles[i];
        if (!gamesChosen(t)) continue;
        chosen++;
        if (!t->installed) { away += t->cloud.version != 0; continue; }
        back += t->st.status == ST_OK && t->st.base;
        conflicts += ssIsConflict(t->st.status);
        open += t->st.status == ST_NOSAVE;
        none += t->st.status == ST_NONE;
    }
    if (!r.ok) say(COL_BAD, "%s", r.msg);
    else if (worthReporting(r.result)) offerReport(r.result);
    else if (r.result != SS_OK) say(COL_BAD, T("No terminó: %s."), T(ssResultText(r.result)));
    else if (conflicts) say(COL_WARN, T("Hay %lu juego(s) con dos partidas distintas. Ábrelos con A y elige una."), conflicts);
    else if (!chosen) say(COL_WARN, T("No hay ningún juego marcado. Márcalos con X."));
    else if (open) say(COL_WARN, T("En %lu juego(s) no se ha podido crear la partida. Ábrelos una vez y vuelve a sincronizar."), open);
    else if (s_recovered && away) say(COL_OK, T("Partidas recuperadas: %lu. Otras %lu son de juegos sin instalar: se descargarán cuando los instales."), back, away);
    else if (s_recovered) say(COL_OK, T("Partidas recuperadas: %lu. Continúa donde lo dejaste."), back);
    else if (none && !gamesAllOfficial()) say(COL_OK, T("Listo. %lu juego(s) aún no tienen partida: se subirá cuando la haya."), none);
    else say(COL_OK, onlyOne() ? T("Todo guardado en la nube.") : T("Todo sincronizado."));
    if (r.ok && r.result == SS_OK) s_recovered = false;
    if (g_app.screen == S_HISTORY) startJob(JOB_HISTORY, T("Leyendo el historial..."), 0);
    else refreshAccount(NULL);
    char luma[16], last[16];
    LumaFit fit = lumaFit(luma, last);
    if (s_offerAuto && !g_autoOn && (fit == LUMA_OLD || fit == LUMA_NEW)) lumaTalk();
    else if (s_offerAuto && !g_autoOn)
        askUser(T("Sincronización automática"), T("Activar"), setAuto,
                T("Con el arranque automático, las partidas se descargan al encender la consola y se suben al cerrar cada juego, sin abrir esta app."));
    s_offerAuto = false;
}

// If the pass never ends, let the user leave. When the session closes the module stops
// writing, and whatever was left halfway is finished in the next one.
static void leaveSync(void)
{
    moduleLeave();
    g_app.syncing = false;
    aptSetHomeAllowed(true);
    aptSetSleepAllowed(true);
    if (g_app.ask.open && g_app.ask.run == stopSync) g_app.ask.open = false;
    if (g_app.pass.first) dropRest();
    else say(COL_WARN, T("Cancelado. No se pierde nada: lo que falta se subirá más tarde."));
}

// Leaves the request on the SD card; the module handles it on the next pass.
static bool writeRequest(const Title *t, const char *fmt, u32 version)
{
    char path[80], what[32];
    snprintf(what, sizeof(what), fmt, version);
    ssGamePath(path, sizeof(path), SD(SS_REQ_DIR), t->id, ".txt");
    if (writeAtomic(path, what, strlen(what))) return true;
    say(COL_BAD, T("No se pudo escribir en la SD."));
    return false;
}

static void useCloud(void) { if (writeRequest(cur(), "cloud %lu", cur()->st.remote)) startSync(); }
static void useLocal(void) { if (writeRequest(cur(), "local %lu", cur()->st.remote)) startSync(); }
static void useUndo(void)  { if (writeRequest(cur(), "undo", 0)) startSync(); }

// ---- First-time setup: picture -> games -> which save stays ----

static bool needsChoice(const Title *t)
{
    return t->pick && t->installed && t->save != SAVE_NO && t->cloud.version && t->st.status != ST_OK;
}

static void pickKnown(void)
{
    for (u32 i = 0; i < g_count; i++) g_titles[i].pick = gamesChosen(&g_titles[i]) || g_titles[i].cloud.selected;
}

static void beginPick(void)
{
    pickKnown();
    gamesSort();
    g_app.gridTop = 0;
    selectTitle(0);
    go(S_PICK);
}

static void beginGames(void) { if (gamesOfficialHere()) go(S_ALL); else beginPick(); }

// It can be left for another day: it shows up again on every start until seen.txt exists.
static void leaveSetup(void)
{
    for (u32 i = 0; i < g_count; i++) g_titles[i].pick = false;
    g_app.setup = false;
    gamesSort();
    go(S_HOME);
    say(COL_DIM, T("La configuración queda para la próxima vez que abras la app."));
}

static void finishSetup(void)
{
    bool ok = true;
    for (u32 i = 0; i < g_count; i++) {
        Title *t = &g_titles[i];
        if (needsChoice(t) && t->keep) ok = writeRequest(t, t->keep == KEEP_LOCAL ? "local %lu" : "cloud %lu", t->cloud.version) && ok;
    }
    for (u32 i = 0; i < g_count; i++) g_titles[i].pick = false;
    g_app.setup = false;
    s_recovered = g_app.recovering;
    g_app.recovering = false;
    remove(SD(SS_BACK_FILE));
    newsUpdate(); // creates seen.txt: setup is done
    go(S_HOME);
    if (!ok) { say(COL_BAD, T("No se pudo escribir en la SD.")); return; }
    s_offerAuto = true;
    startSync();
}

static void endPick(void)
{
    u32 choices = 0;
    gamesLoadSelection();
    for (u32 i = 0; i < g_count; i++) {
        const Title *t = &g_titles[i];
        if (t->pick) ssListAdd(&g_sel, t->id);
        else if (!t->cloud.selected) ssListRemove(&g_sel, t->id); // selected before going back, and no longer
    }
    if (!gamesSaveSelection()) { say(COL_BAD, T("No se pudo guardar la lista en la SD.")); return; }
    gamesLoadStates();
    for (u32 i = 0; i < g_count; i++) {
        Title *t = &g_titles[i];
        if (!needsChoice(t)) continue;
        choices++;
        // Recovering: a game opened on the new card has a newer save with nothing in it. Unless this
        // console knows which version it started from, the cloud one is the one to go back to.
        t->keep = gamesNewest(t) == KEEP_LOCAL && !(g_app.recovering && !t->st.base) ? KEEP_LOCAL : KEEP_CLOUD;
    }
    if (choices) go(S_MERGE); else finishSetup();
}

static void pickOfficial(void)
{
    if (gamesSelectOfficial(true) < 0) { say(COL_BAD, T("No se pudo guardar la lista en la SD.")); return; }
    pickKnown();
    endPick();
}

// ---- Removing a console or computer from the account ----

static Device s_gone; // the one being removed: the list may change in the meantime

static void removeDevice(void)
{
    Job j = {.kind = JOB_REMOVE, .cfg = g_cfg};
    snprintf(j.name, sizeof(j.name), "%s", s_gone.id);
    runJob(&j, strcmp(s_gone.id, g_cfg.device) == 0 ? T("Cerrando sesión...") : T("Quitando el equipo..."));
}

static void askRemove(int i)
{
    s_gone = g_devices[i];
    if (i == g_me) {
        askUser(T("¿Cerrar sesión en esta consola?"), T("Cerrar sesión"), removeDevice,
                T("Dejará de sincronizar y saldrá de la lista de tus equipos.\n\nTus partidas no se borran, ni aquí ni en la nube."));
        return;
    }
    char title[96];
    snprintf(title, sizeof(title), T("¿Quitar %s?"), s_gone.name);
    askUser(title, T("Quitar"), removeDevice, "%s\n\n%s", T("Dejará de sincronizar. Sus partidas no se borran."),
            g_cfg.repo[0] ? T("Si lo has perdido, quita también el permiso de Resume en la web de GitHub.") : "");
}

// As if it had just been installed. The saves, and what is known about them, stay.
static void signedOut(void)
{
    remove(SD(SS_CONFIG_FILE));
    ghSignOut();
    remove(SD(SS_CLOUD_FILE));
    gamesWait();
    remove(SD(SS_SEEN_FILE));
    remove(SD(SS_BACK_FILE));
    configLoad();
    gamesForgetCloud();
    gamesLoadStates();
    selectTitle(0);
    moduleReload();
    s_pair.addr[0] = '\0';
    g_app.name[0] = '\0';
    g_app.offline = 0;
    g_app.setup = true;
    g_app.recovering = false;
    go(S_SERVER);
}

static void removeDone(const Job *j)
{
    if (strcmp(j->name, j->cfg.device) == 0) { // here it is done in any case
        if (j->result == SS_CANCELLED) return;
        bool left = j->result != SS_OK || j->status != 200;
        signedOut();
        if (left) say(COL_WARN, T("Sesión cerrada. Esta consola sigue en la lista: quítala desde otro equipo."));
        else say(COL_OK, T("Sesión cerrada. Tus partidas siguen aquí."));
        return;
    }
    if (j->result != SS_OK) { say(COL_BAD, T("No se pudo: %s."), whyNot(j)); return; }
    if (j->status == 404) { say(COL_BAD, T("Tu servidor tiene una versión antigua de Resume. Actualízalo para poder quitar equipos.")); return; }
    if (j->status != 200) { say(COL_BAD, T("La nube no lo ha aceptado. Inténtalo de nuevo.")); return; }
    refreshAccount(NULL);
    say(COL_OK, T("%s ya no está en tu cuenta."), s_gone.name);
}

// ---- End of each job ----

static void accountDone(const Job *j)
{
    u64 keep = cur() ? cur()->id : 0;
    g_app.offline = j->result == SS_OK ? 0 : j->result == SS_ERR_AUTH ? 2 : 1;
    if (j->result == SS_ERR_AUTH && !g_app.setup) {
        say(COL_BAD, g_cfg.repo[0] ? T("GitHub ya no permite el acceso a esta consola, o falta el repositorio. Ve a Ajustes, Servidor, GitHub.") :
            T("Tu servidor ya no reconoce esta consola. Ve a Ajustes, Servidor."));
        return;
    }
    if (j->result != SS_OK) {
        if (g_app.setup && s_askWho) { go(S_SERVER); say(COL_BAD, T("No se pudo leer tu cuenta: %s. Inténtalo de nuevo con \"Seguir como está\"."), whyNot(j)); }
        else if (g_app.setup) { beginGames(); say(COL_BAD, T("No se pudo leer tu cuenta: %s."), whyNot(j)); }
        s_askWho = false;
        return;
    }
    if (!gamesMerge(g_overview, g_overviewLen)) say(COL_BAD, T("La respuesta de la nube no es válida."));
    gamesUseStates();
    s_iconsAsk = true;
    if (!keep) selectTitle(0);
    for (u32 i = 0; i < g_count; i++) if (g_titles[i].id == keep) selectTitle(i);
    if (g_app.setup) {
        s_firstLook = false;
        if (s_askWho) { s_askWho = false; whoIsIt(); }
        else if (myDesign() < 0 && g_me >= 0) openDesigns(); // recovered, but it never had a picture
        else beginGames();
        return;
    }
    if (!s_firstLook) return;
    s_firstLook = false;
    newsUpdate();
    if (g_newsCount && g_app.screen == S_HOME && !g_app.ask.open) go(S_NEWS);
}

// ---- New versions of the app ----

static void lookForUpdate(bool asked)
{
    Job j = {.kind = JOB_UPLOOK, .on = asked};
    s_lookUp = false;
    if (updatePossible()) runJob(&j, asked ? T("Buscando una versión nueva...") : NULL);
    else if (asked) say(COL_WARN, T("No se encuentra el archivo de la app. Descarga la versión nueva desde GitHub."));
}

static void installUpdate(void)
{
    static char text[48];
    Job j = {.kind = JOB_UPGET};
    snprintf(text, sizeof(text), T("Instalando la %s..."), g_newVersion);
    aptSetHomeAllowed(false); // halfway through is a bad moment to leave
    aptSetSleepAllowed(false);
    runJob(&j, text);
    if (!jobRunning()) { aptSetHomeAllowed(true); aptSetSleepAllowed(true); }
}

static void offerUpdate(void)
{
    askUser(T("Hay una versión nueva"), T("Actualizar"), installUpdate, T("Resume %s. Tienes la %s.\n\nSe descarga de GitHub. %s Tus partidas y ajustes no cambian."),
            g_newVersion, VERSION, updateRestarts() ? T("Al terminar, la app se volverá a abrir sola.") : T("Al terminar, tendrás que volver a abrir la app."));
}

static void updateFound(const Job *j)
{
    char was[16] = "";
    if (j->on) {
        if (j->result != SS_OK) say(COL_BAD, T("No se pudo comprobar: %s."), whyNot(j));
        else if (g_newVersion[0]) offerUpdate();
        else if (j->status == 200) say(COL_OK, T("Ya tienes la última versión."));
        else say(COL_WARN, T("En GitHub no hay ninguna versión publicada."));
        return;
    }
    // On its own it is offered only once; from then on, it is in the settings.
    FILE *f = fopen(SD(SS_ASKED_FILE), "r");
    if (f) { if (fscanf(f, "%15s", was) != 1) was[0] = '\0'; fclose(f); }
    Screen s = g_app.screen;
    if (!g_newVersion[0] || strcmp(was, g_newVersion) == 0 || g_app.ask.open || g_app.syncing || s_queued.kind != JOB_NONE ||
        (s != S_HOME && s != S_NEWS && s != S_SETTINGS && s != S_SERVER)) return;
    writeAtomic(SD(SS_ASKED_FILE), g_newVersion, strlen(g_newVersion));
    offerUpdate();
}

static void leaveApp(void) { s_quit = true; }

static void restart(void)
{
    musicStop();
    soundStop();
    if (R_FAILED(APT_HardwareResetAsync())) say(COL_WARN, T("No se ha podido reiniciar. Apaga la consola y enciéndela otra vez."));
}

static void updateDone(const Job *j)
{
    g_upDone = 0;
    aptSetHomeAllowed(true);
    aptSetSleepAllowed(true);
    if (j->result != SS_OK) say(COL_BAD, T("No se pudo actualizar: %s. Sigues con la versión anterior."), whyNot(j));
    else if (j->status != 200) say(COL_BAD, j->status == 500 ? T("La consola no ha permitido instalarla. Sigues con la versión anterior.") : T("Esa versión ya no está en GitHub."));
    else if (updateRestarts()) { aptSetChainloaderToSelf(); leaveApp(); }
    else askUser(T("Actualizada"), T("Salir"), leaveApp, T("La versión %s se instalará al salir. Vuelve a abrir la app desde el Homebrew Launcher."), g_newVersion);
}

static void jobDone(const Job *j)
{
    char addr[96];
    g_app.busy = NULL;
    if (j->kind == JOB_LUMA) { lumaChecked(j); return; }
    if (j->kind == JOB_REPORT) { reportDone(j); return; }
    if (j->kind == JOB_REMOVE) { removeDone(j); return; }
    if (j->result == SS_ERR_AUTH && g_paired && access(SD(SS_CONFIG_FILE), F_OK) != 0) { // the engine has closed its session
        signedOut();
        say(COL_WARN, T("Esta consola se ha quitado de tu cuenta desde otro equipo. Tus partidas siguen aquí."));
        return;
    }
    if (j->kind == JOB_OVERVIEW) { accountDone(j); return; }
    if (j->kind == JOB_ICONS) { s_icons = j->result == SS_CANCELLED; return; } // something else came first: go on later
    if (j->kind == JOB_UPLOOK) { updateFound(j); return; }
    if (j->kind == JOB_UPGET) { updateDone(j); return; }
    if (j->kind == JOB_GHLOGIN || j->kind == JOB_GHREPOS) { reposDone(j); return; }
    if (j->kind == JOB_GHJOIN && j->result == SS_OK && g_paired && !g_app.setup && strcmp(j->cfg.device, g_cfg.device) == 0) {
        if (!configSave(&j->cfg)) { say(COL_BAD, T("No se pudo guardar en la SD.")); return; }
        s_pair.addr[0] = '\0';
        go(S_SETTINGS);
        moduleReload();
        refreshAccount(NULL);
        say(COL_OK, T("Conectada otra vez con GitHub."));
        return;
    }
    if (j->kind == JOB_PAIR || j->kind == JOB_GHJOIN) {
        if (j->result != SS_OK) go(S_SERVER);
        if (j->result != SS_OK && j->kind == JOB_GHJOIN) { say(COL_BAD, T("No se pudo usar ese repositorio: %s."), whyNot(j)); return; }
        if (j->result == SS_ERR_AUTH) { say(COL_BAD, T("El código ha caducado o ya se ha usado. Pulsa de nuevo \"Emparejar una consola\" en la web.")); return; }
        if (j->result != SS_OK) { say(COL_BAD, T("No se pudo emparejar: %s."), whyNot(j)); return; }
        if (!configSave(&j->cfg)) { say(COL_BAD, T("No se pudo guardar en la SD.")); return; }
        remove(SD(SS_CLOUD_FILE)); // belonged to the previous account
        gamesWait();
        remove(SD(SS_SEEN_FILE));
        configLoad();
        gamesLoadStates();
        moduleReload();
        s_pair.addr[0] = '\0';
        g_me = -1;
        g_app.setup = true;
        g_app.recovering = false;
        remove(SD(SS_BACK_FILE));
        g_app.name[0] = '\0';
        go(S_SERVER);
        lookAccount();
        return;
    }
    if (j->result != SS_OK) {
        if (j->kind == JOB_TEST && j->on && j->result == SS_ERR_AUTH) needCode(); // it is another server
        else if (j->kind == JOB_TEST && j->on) {
            ssFormatAddress(&s_newCfg, addr, sizeof(addr));
            askUser(T("No ha funcionado"), T("Guardar igual"), saveAddress, T("%s: %s.\n\n¿Guardar esta dirección de todas formas?"),
                    addr, whyNot(j));
        } else if (worthReporting(j->result)) offerReport(j->result);
        else say(COL_BAD, T("No se pudo: %s."), whyNot(j));
        if (j->kind == JOB_HISTORY && g_app.screen == S_HISTORY && !g_historyCount) g_app.screen = S_GAME;
        return;
    }
    switch (j->kind) {
    case JOB_ME:
        if (j->status != 200) { say(COL_BAD, T("Ese nombre no es válido.")); break; }
        if (!g_app.setup) go(S_SETTINGS);
        refreshAccount(g_app.setup ? T("Buscando tus juegos...") : T("Guardando..."));
        break;
    case JOB_ADOPT: adopted(j); break;
    case JOB_CLOCK: {
        char msg[400] = "";
        if (clockNow(msg, sizeof(msg))) { s_clockWait = 60 * 40; g_app.busy = T("Ajustando la hora..."); }
        else say(COL_BAD, "%s", msg);
        break;
    }
    case JOB_TEST:
        if (j->on) saveAddress();
        else say(COL_OK, T("Conexión correcta. Usuario: %s."), j->user);
        break;
    case JOB_RESTORE:
        if (j->status == 200) {
            if (writeRequest(cur(), "cloud %lu", j->made)) startSync();
            // Without the module the request stays on the SD card, and the cloud has already changed: show it.
            if (!g_app.syncing) startJob(JOB_HISTORY, T("Leyendo el historial..."), 0);
        } else {
            say(COL_WARN, T("La nube ha cambiado mientras tanto. Revisa la lista de nuevo."));
            startJob(JOB_HISTORY, T("Leyendo el historial..."), 0);
        }
        break;
    case JOB_PIN:
        if (j->status != 200) say(COL_BAD, T("Ya hay demasiadas partidas fijadas en este juego."));
        break;
    default:
        if (j->status != 200) { g_historyCount = 0; say(COL_BAD, T("La nube no reconoce este juego.")); }
    }
}

// ---- Rows of each list ----

static Row *add(Action a, Icon icon, u32 color, const char *title)
{
    static u32 n;
    if (a == A_RESET) { n = g_app.rowCount = 0; return NULL; }
    if (n == MAX_ROWS) n--;
    Row *r = &s_rows[n++];
    g_app.rowCount = n;
    memset(r, 0, sizeof(*r));
    r->act = a;
    r->icon = icon;
    r->color = color;
    r->design = -2;
    snprintf(r->title, sizeof(r->title), "%s", title);
    return r;
}

static void rowsGame(const Title *t)
{
    bool on = gamesChosen(t);
    Row *r;
    if (on && ssIsConflict(t->st.status)) {
        add(A_CLOUD, I_CLOUD, COL_WARN, T("Usar la de la nube"));
        add(A_LOCAL, I_CONSOLE, COL_WARN, T("Usar la de esta consola"));
    }
    r = add(A_TOGGLE, I_SYNC, COL_LEAF, T("Sincronizar este juego"));
    snprintf(r->sub, sizeof(r->sub), "%s", onlyOne() ? T("Su partida se guarda en la nube") : T("En todos tus equipos"));
    r->sw = on ? SW_ON : SW_OFF;
    if (g_paired && (t->cloud.version || t->st.remote)) {
        r = add(A_HISTORY, I_CLOCK, COL_MAIN, T("Historial de partidas"));
        snprintf(r->sub, sizeof(r->sub), T("Volver a un punto anterior"));
    }
    if (on && t->st.backups) {
        r = add(A_UNDO, I_UNDO, COL_SUN, T("Deshacer la última descarga"));
        snprintf(r->sub, sizeof(r->sub), T("Recupera la copia guardada en la SD"));
    }
    if (on && t->st.status == ST_ERROR) add(A_REPORT, I_WARN, COL_BAD, T("Informar de un error"));
}

static void rowsHistory(void)
{
    for (u32 i = 0; i < g_historyCount; i++) {
        const SaveVersion *v = &g_history[i];
        Row *r = add(A_VERSION, I_STAR, COL_WARN, "");
        r->design = v->design;
        r->star = v->pinned;
        snprintf(r->title, sizeof(r->title), "%s", v->device);
        whenText(v->time, r->sub, sizeof(r->sub));
        if (i == 0) r->pill = T("Actual");
    }
}

static void rowsNews(void)
{
    char when[64];
    for (u32 i = 0; i < g_newsCount; i++) {
        const News *n = &g_news[i];
        const Title *t = n->tid ? gamesFind(n->tid) : NULL;
        if (n->tid && !t) continue;
        Row *r = add(t ? A_OPEN : A_NONE, I_GAME, COL_MAIN, t ? t->name : g_devices[n->device].name);
        r->tid = n->tid;
        if (!t) {
            r->design = g_devices[n->device].design;
            snprintf(r->sub, sizeof(r->sub), T("Consola nueva en tu cuenta"));
            continue;
        }
        r->game = t;
        whenText(t->cloud.saved ? t->cloud.saved : t->cloud.created, when, sizeof(when));
        if (ssIsConflict(t->st.status)) { snprintf(r->sub, sizeof(r->sub), T("Dos partidas distintas: elige una")); r->pill = T("Elegir"); r->todo = true; }
        else {
            snprintf(r->sub, sizeof(r->sub), T("De %s, %s"), t->cloud.device, when);
            r->pill = !t->installed ? T("En la nube") : t->st.base >= t->cloud.version ? T("Ya está") : T("Pendiente");
            r->todo = t->installed && t->st.base < t->cloud.version;
        }
    }
}

static void rowsMerge(void)
{
    for (u32 i = 0; i < g_count; i++) {
        const Title *t = &g_titles[i];
        if (!needsChoice(t)) continue;
        Row *r = add(A_KEEP, I_GAME, COL_MAIN, t->name);
        r->tid = t->id;
        r->game = t;
        snprintf(r->sub, sizeof(r->sub), T("Se queda la de %s"), t->keep == KEEP_LOCAL ? T("esta consola") : t->cloud.device);
        r->pill = t->keep == KEEP_LOCAL ? T("Aquí") : T("Nube");
    }
}

static void rowsServer(void)
{
    Row *r;
    if (g_paired && g_app.setup) {
        r = add(A_KEEPSRV, I_CHECK, COL_OK, T("Seguir como está"));
        ssFormatAddress(&g_cfg, r->sub, sizeof(r->sub));
    }
    if (GH_CLIENT[0]) {
        r = add(A_GITHUB, I_CLOUD, COL_MAIN, T("GitHub, un repositorio"));
        snprintf(r->sub, sizeof(r->sub), T("Lo creas tú y solo se accede a ese"));
    }
    if (GH_OAUTH[0]) {
        r = add(A_GHALL, I_CLOUD, COL_LEAF, T("GitHub automático"));
        snprintf(r->sub, sizeof(r->sub), T("Entras con el teléfono y se crea solo"));
    }
    r = add(A_SCAN, I_QR, COL_GRAPE, GH_ANY ? T("Mi servidor, con el código QR") : T("Escanear el código QR"));
    snprintf(r->sub, sizeof(r->sub), T("El que aparece en su web, con la cámara"));
    r = add(A_TYPE, I_PEN, COL_GRAPE, GH_ANY ? T("Mi servidor, escribiéndolo") : T("Escribir la dirección"));
    snprintf(r->sub, sizeof(r->sub), T("Por ejemplo, saves.midominio.com"));
    if (!g_paired || g_cfg.repo[0]) return;
    r = add(A_CODE, I_LINK, COL_MAIN, T("Emparejar con un código nuevo"));
    snprintf(r->sub, sizeof(r->sub), T("Si has quitado esta consola en la web"));
}

static void rowsRepo(void)
{
    for (u32 i = 0; i < g_ghRepoCount; i++) {
        Row *r = add(A_GHPICK, I_CLOUD, g_ghRepos[i].closed ? COL_OK : COL_DIM, g_ghRepos[i].name);
        snprintf(r->sub, sizeof(r->sub), g_ghRepos[i].closed ? T("Guardar aquí las partidas") : T("No sirve: cualquiera puede verlo"));
        r->pill = g_ghRepos[i].closed ? T("Privado") : T("Público");
        r->value = (int)i;
    }
    Row *r = add(A_GHNEW, I_QR, COL_MAIN, g_ghRepoCount ? T("Crear otro repositorio") : T("1. Crea un repositorio"));
    snprintf(r->sub, sizeof(r->sub), T("Escanea el QR de arriba con el teléfono"));
    r = add(A_GHGIVE, I_QR, COL_MAIN, g_ghRepoCount ? T("Dar permiso a otro") : T("2. Dale permiso a Resume"));
    snprintf(r->sub, sizeof(r->sub), T("Solo a ese repositorio, con el otro QR"));
    r = add(A_GHAGAIN, I_CHECK, COL_OK, g_ghRepoCount ? T("Listo: buscar de nuevo") : T("3. Listo"));
}

static void rowsAll(void)
{
    Row *r = add(A_ALLYES, I_CHECK, COL_OK, T("Sí, todos"));
    snprintf(r->sub, sizeof(r->sub), T("Y los que instales después"));
    r = add(A_ALLNO, I_GAME, COL_MAIN, T("No, los elijo yo"));
    snprintf(r->sub, sizeof(r->sub), T("Uno a uno, de una lista"));
}

static void rowsWho(void)
{
    char when[64];
    Row *r;
    if (g_app.match >= 0 && g_app.match < (int)g_deviceCount) {
        r = add(A_WHO, I_CHECK, COL_OK, T("Sí, soy yo"));
        r->design = g_devices[g_app.match].design;
        r->value = g_app.match;
        snprintf(r->sub, sizeof(r->sub), T("Recuperar mis partidas"));
        r = add(A_NOTME, I_CONSOLE, COL_MAIN, T("No, es otra"));
        snprintf(r->sub, sizeof(r->sub), T("Una nueva, u otra de la cuenta"));
        return;
    }
    r = add(A_NEWONE, I_STAR, COL_SUN, T("Es una consola nueva"));
    snprintf(r->sub, sizeof(r->sub), T("Se añade a tu cuenta"));
    for (int i = 0; i < (int)g_deviceCount; i++) {
        if (i == g_me || uiIsPc(g_devices[i].design)) continue;
        u32 n = gamesOf(i);
        r = add(A_WHO, I_CONSOLE, COL_MAIN, g_devices[i].name);
        r->design = g_devices[i].design;
        r->value = i;
        whenText(g_devices[i].seen, when, sizeof(when));
        snprintf(r->sub, sizeof(r->sub), n == 1 ? T("%lu partida. Vista %s") : T("%lu partidas. Vista %s"), n, when);
    }
}

static int s_live = -1; // remembered: this is asked on every frame, and the SD card is slow
static void rowsSettings(void)
{
    // In groups, each in its colour: the account, syncing, the console and the app itself.
    Row *r = add(A_SERVER, I_SERVER, COL_MAIN, T("Servidor"));
    if (g_paired) ssFormatAddress(&g_cfg, r->sub, sizeof(r->sub));
    else snprintf(r->sub, sizeof(r->sub), GH_ANY ? T("GitHub o uno tuyo") : T("Con un código QR o escribiéndolo"));
    if (g_paired) {
        r = add(A_CONSOLE, I_CONSOLE, COL_MAIN, T("Esta consola"));
        r->design = myDesign();
        snprintf(r->sub, sizeof(r->sub), "%s", g_me >= 0 ? g_devices[g_me].name : T("Nombre e imagen"));
        if (g_deviceCount) {
            r = add(A_DEVICES, I_LINK, COL_MAIN, T("Tus equipos"));
            snprintf(r->sub, sizeof(r->sub), T("Quitar uno o cerrar sesión"));
        }
        add(A_TEST, I_LINK, COL_MAIN, T("Probar la conexión"));
    }
    r = add(A_AUTO, I_POWER, COL_LEAF, T("Arranque automático"));
    snprintf(r->sub, sizeof(r->sub), T("Sincroniza sin abrir esta app"));
    r->sw = g_autoOn ? SW_ON : SW_OFF;
    char luma[16], last[16];
    LumaFit fit = lumaFit(luma, last);
    if (fit != LUMA_NONE) {
        r = add(A_LUMA, fit == LUMA_FITS ? I_CHECK : I_WARN, fit == LUMA_FITS ? COL_LEAF : COL_WARN, "Luma3DS");
        if (fit == LUMA_OLD) snprintf(r->sub, sizeof(r->sub), T("Tienes la %s. Actualízala"), luma);
        else if (fit == LUMA_NEW) snprintf(r->sub, sizeof(r->sub), T("Tienes la %s. Pulsa para comprobarla"), luma);
        else snprintf(r->sub, sizeof(r->sub), T("Tienes la %s. Compatible hasta la %s"), luma, last);
    }
    if (g_paired) {
        r = add(A_ALL, I_GAME, COL_LEAF, T("Todos los juegos oficiales"));
        snprintf(r->sub, sizeof(r->sub), T("Y los que instales después"));
        r->sw = gamesAllOfficial() ? SW_ON : SW_OFF;
    }
    r = add(A_LIVE, I_UP, COL_LEAF, T("Subir mientras juegas"));
    snprintf(r->sub, sizeof(r->sub), T("Y al cerrar la tapa"));
    if (s_live < 0) s_live = access(SD(SS_NOLIVE_FILE), F_OK) != 0;
    r->sw = s_live ? SW_ON : SW_OFF;
    r = add(A_MODULE, I_SYNC, COL_LEAF, T("Módulo de sincronización"));
    snprintf(r->sub, sizeof(r->sub), g_running ? T("Funcionando") : T("Parado. Pulsa A para arrancarlo"));
    r = add(A_CLOCK, I_CLOCK, COL_GRAPE, T("Reloj"));
    snprintf(r->sub, sizeof(r->sub), "%s", g_app.city >= 0 ? tzCities[g_app.city].name : T("Desactivado: la hora se ajusta a mano"));
    r = add(A_MUSIC, I_NOTE, COL_GRAPE, T("Música"));
    snprintf(r->sub, sizeof(r->sub), "%s", !musicOn() ? T("Sin música") : musicNoDsp() ? T("Falta el archivo dspfirm.cdc") : T("Suave, de fondo"));
    r->sw = musicOn() ? SW_ON : SW_OFF;
    r = add(A_SOUND, I_SOUND, COL_GRAPE, T("Sonidos"));
    snprintf(r->sub, sizeof(r->sub), "%s", !soundOn() ? T("Sin sonidos") : soundNoDsp() ? T("Falta el archivo dspfirm.cdc") : T("Al pulsar botones"));
    r->sw = soundOn() ? SW_ON : SW_OFF;
    r = add(A_LIGHT, I_LIGHT, COL_GRAPE, T("Luz"));
    if (g_app.light.mode == LIGHT_NONE) snprintf(r->sub, sizeof(r->sub), "%s", T("Sin luz"));
    else snprintf(r->sub, sizeof(r->sub), "%s · %s", T(g_lightModes[g_app.light.mode]), T(g_lightColors[g_app.light.color]));
    r = add(A_LANG, I_GLOBE, COL_GRAPE, langNow() ? T("Idioma") : "Language");
    snprintf(r->sub, sizeof(r->sub), "%s", g_langs[langNow()].name);
    r = add(A_UPDATE, I_DOWN, COL_RUST, T("Actualizar Resume"));
    if (g_newVersion[0]) snprintf(r->sub, sizeof(r->sub), T("Hay una versión nueva: %s"), g_newVersion);
    else snprintf(r->sub, sizeof(r->sub), T("Tienes la %s"), VERSION);
    r = add(A_REPORT, I_WARN, COL_RUST, T("Informar de un error"));
    snprintf(r->sub, sizeof(r->sub), T("Envía el registro de esta consola"));
}

static void addDevice(int i)
{
    char when[64];
    Row *r = add(A_DEVICE, I_CONSOLE, COL_MAIN, g_devices[i].name);
    r->design = g_devices[i].design;
    r->value = i;
    if (i == g_me) { r->pill = T("Esta"); snprintf(r->sub, sizeof(r->sub), T("Cerrar sesión")); return; }
    whenText(g_devices[i].seen, when, sizeof(when));
    snprintf(r->sub, sizeof(r->sub), T("Última vez: %s"), when);
}

static void rowsDevices(void)
{
    if (g_me >= 0) addDevice(g_me); // this one first
    for (int i = 0; i < (int)g_deviceCount; i++) if (i != g_me) addDevice(i);
}

static void rowsLang(void)
{
    Row *r = add(A_LANGSET, I_CONSOLE, COL_GRAPE, T("El de la consola"));
    r->value = -1;
    if (langAuto()) r->pill = T("Elegido");
    for (int i = 0; i < LANG_COUNT; i++) {
        r = add(A_LANGSET, I_GLOBE, COL_MAIN, g_langs[i].name);
        r->value = i;
        if (!langAuto() && i == langNow()) r->pill = T("Elegido");
    }
}

const char *const g_lightColors[LIGHT_COLORS] = {N("Turquesa"), N("Morado"), N("Rosa"), N("Rojo"), N("Naranja"), N("Amarillo"), N("Celeste"), N("Blanco")};
const char *const g_lightModes[LIGHT_MODES] = {N("Respiración"), N("Doble parpadeo"), N("Sin luz")};
u32 lightInk(int color)
{
    static const u32 rgb[LIGHT_COLORS] = {0x1AAE9F, 0x8A4FE0, 0xE8559A, 0xD83A3A, 0xF07A1A, 0xE0A800, 0x58B4EA, 0xA9B6C6};
    return color < LIGHT_COLORS ? RGB(rgb[color]) : COL_LINE;
}
static void rowsLight(void)
{
    for (int i = 0; i < LIGHT_MODES; i++) {
        add(A_LIGHTMODE, I_LIGHT, COL_GRAPE, T(g_lightModes[i]))->value = i;
    }
    for (int i = 0; i < LIGHT_COLORS; i++) {
        add(A_LIGHTCOLOR, I_LIGHT, lightInk(i), T(g_lightColors[i]))->value = i;
    }
}

void lightCell(u32 i, int *x, int *y, int *w, int *h)
{
    bool mode = i < LIGHT_MODES;
    if (!mode) i -= LIGHT_MODES;
    *w = mode ? 98 : 72;
    *h = mode ? 60 : 62;
    *x = 8 + (mode ? i * 103 : i % 4 * 77);
    *y = mode ? 34 : 105 + i / 4 * 67;
}

static bool s_lightNew; // not on the SD card yet
static void saveLight(Light l)
{
    g_app.light = l;
    s_said = COL_OK;
    s_lightNew = true;
}

// To the SD card in another thread: it takes long enough to be noticed. Several in a row, only the last one.
static struct { Thread t; volatile bool done; bool ok; Light light; } s_lightOut;
static void writeLight(void *arg)
{
    char b[32];
    (void)arg;
    s_lightOut.ok = writeAtomic(SD(SS_LIGHT_FILE), b, lightFormat(s_lightOut.light, b, sizeof(b)));
    s_lightOut.done = true;
}

static void storeLight(bool wait)
{
    if (s_lightOut.t && (wait || s_lightOut.done)) {
        threadJoin(s_lightOut.t, U64_MAX);
        threadFree(s_lightOut.t);
        s_lightOut.t = NULL;
        if (!s_lightOut.ok) say(COL_BAD, T("No se pudo guardar en la SD."));
    }
    if (!s_lightNew || s_lightOut.t) return;
    s_lightNew = false;
    s_lightOut.light = g_app.light;
    s_lightOut.done = false;
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    s_lightOut.t = wait ? NULL : threadCreate(writeLight, NULL, 0x4000, prio + 1, -2, false);
    if (!s_lightOut.t) writeLight(NULL);
}

// In its settings, the light shows the row that is chosen. Only once around each time, so that it never stays on.
static void showLight(void)
{
    static u64 next;
    static bool lit;
    const Row *r = g_app.screen == S_LIGHT && !g_app.syncing && g_app.rowCount ? &s_rows[g_app.row] : NULL;
    Light l = g_app.light;
    u64 now = osGetTime();
    if (!r) {
        if (lit) lightSend(lightOff());
        lit = false;
        g_app.lightSeen.mode = LIGHT_MODES;
        return;
    }
    if (r->act == A_LIGHTMODE) l.mode = r->value;
    else { l.color = r->value; if (l.mode == LIGHT_NONE) l.mode = LIGHT_BREATH; }
    if (l.color != g_app.lightSeen.color || l.mode != g_app.lightSeen.mode) { g_app.lightSeen = l; next = now + 250; } // not for each row when going fast
    if (now < next) return;
    if (l.mode == LIGHT_NONE) { if (lit) lightSend(lightOff()); lit = false; return; }
    lightSend(lightRound(l));
    lit = true;
    next = now + (l.mode == LIGHT_BREATH ? 4100 : 3100);
}

static void rowsClock(void)
{
    Row *r = add(A_CLOCKSW, I_CLOCK, COL_SUN, T("Ajustar la hora al encender"));
    snprintf(r->sub, sizeof(r->sub), "%s", g_app.city >= 0 ? T("Desactívalo si prefieres otra hora") : T("Desactivado: ajústala a mano"));
    r->sw = g_app.city >= 0 ? SW_ON : SW_OFF;
    if (g_app.city >= 0) add(A_CLOCKNOW, I_SYNC, COL_MAIN, T("Ajustar la hora ahora"));
    for (int i = 0; i < tzCount; i++) {
        r = add(A_CITY, I_PIN, i == g_app.city ? COL_MAIN : COL_DIM, tzCities[i].name);
        r->value = i;
        if (i == g_app.city) r->pill = T("Elegida");
    }
}

u32 visibleRows(void) { return g_app.screen == S_MERGE ? 4 : g_app.screen == S_LIGHT ? MAX_ROWS : 5; }

static void buildRows(void)
{
    add(A_RESET, 0, 0, "");
    switch (g_app.screen) {
    case S_GAME: if (cur()) rowsGame(cur()); break;
    case S_HISTORY: rowsHistory(); break;
    case S_NEWS: rowsNews(); break;
    case S_MERGE: rowsMerge(); break;
    case S_SETTINGS: rowsSettings(); break;
    case S_CLOCK: rowsClock(); break;
    case S_LANG: rowsLang(); break;
    case S_LIGHT: rowsLight(); break;
    case S_DEVICES: rowsDevices(); break;
    case S_SERVER: rowsServer(); break;
    case S_ALL: rowsAll(); break;
    case S_GHREPO: rowsRepo(); break;
    case S_WHO: rowsWho(); break;
    default: break;
    }
    for (u32 i = 0; s_flipping && i < g_app.rowCount; i++)
        if (s_rows[i].act == s_flip.act && s_rows[i].sw) s_rows[i].sw = s_rows[i].sw == SW_ON ? SW_OFF : SW_ON;
    u32 n = g_app.rowCount, vis = visibleRows();
    if (g_app.row >= n) g_app.row = n ? n - 1 : 0;
    if (g_app.row < g_app.rowTop && !g_app.pan.on) g_app.rowTop = g_app.row;
    if (g_app.row >= g_app.rowTop + vis && !g_app.pan.on) g_app.rowTop = g_app.row - vis + 1;
    if (g_app.rowTop + vis > n) g_app.rowTop = n > vis ? n - vis : 0;
    g_rowsView = s_rows;
}

// ---- What each row does ----

static void restorePicked(void) { startJob(JOB_RESTORE, T("Recuperando la partida..."), s_pick); }

static void toggleGame(void)
{
    const char *error;
    if (!cur()) return;
    if (!gamesToggle(cur(), &error)) { say(COL_BAD, "%s", error); return; }
    g_app.status[0] = '\0';
    gamesLoadState(cur());
    moduleReload();
}

static void toggleAll(void)
{
    if (gamesAllOfficial()) {
        if (!gamesNotAll()) say(COL_BAD, T("No se pudo guardar en la SD."));
        else say(COL_OK, T("Los que ya están marcados no cambian. Los nuevos tendrás que marcarlos tú."));
        return;
    }
    int n = gamesSelectOfficial(true);
    if (n < 0) { say(COL_BAD, T("No se pudo guardar la lista en la SD.")); return; }
    gamesLoadStates();
    gamesSort();
    selectTitle(0);
    moduleReload();
    if (n && g_paired) { startSync(); return; } // right away, with the screen that tells how it goes
    if (n) say(COL_OK, T("Juegos añadidos: %d. Los que instales se añaden al abrir Resume. Si no quieres alguno, quítalo de la lista."), n);
    else say(COL_OK, T("Ya estaban todos. Los que instales se añaden al abrir Resume."));
}

static void setCity(int city)
{
    char msg[400] = "";
    bool ok = clockSet(city, msg, sizeof(msg));
    say(ok ? COL_OK : COL_BAD, "%s", msg);
    g_app.city = clockCity();
}

static void toggleAudio(bool on, bool (*set)(bool), bool (*noDsp)(void))
{
    if (!set(on)) say(COL_BAD, T("No se pudo guardar en la SD."));
    else if (on && noDsp()) say(COL_WARN, T("Falta el archivo de sonido (dspfirm). Pulsa L + abajo + SELECT y, en Miscellaneous options, Dump DSP firmware. Luego vuelve a abrir Resume."));
    else g_app.status[0] = '\0';
}
static void toggleMusic(void) { toggleAudio(!musicOn(), musicSet, musicNoDsp); }
static void toggleSound(void) { toggleAudio(!soundOn(), soundSet, soundNoDsp); }

static void toggleLive(void)
{
    bool off = access(SD(SS_NOLIVE_FILE), F_OK) == 0;
    s_live = -1;
    bool ok = off ? remove(SD(SS_NOLIVE_FILE)) == 0 : writeAtomic(SD(SS_NOLIVE_FILE), "1", 1);
    if (!ok) say(COL_BAD, T("No se pudo guardar en la SD."));
    else say(COL_OK, off ? T("Se subirá mientras juegas y al cerrar la tapa.") : T("Solo se subirá al cerrar el juego."));
    if (ok) moduleReload();
}

static void act(const Row *r)
{
    char when[64];
    Title *t;
    switch (r->act) {
    case A_TOGGLE: toggleGame(); break;
    case A_OPEN:
        for (u32 i = 0; i < g_count; i++) if (g_titles[i].id == r->tid) selectTitle(i);
        go(S_GAME);
        break;
    case A_KEEP:
        t = gamesFind(r->tid);
        if (t) t->keep = t->keep == KEEP_LOCAL ? KEEP_CLOUD : KEEP_LOCAL;
        break;
    case A_HISTORY:
        g_historyCount = 0;
        go(S_HISTORY);
        startJob(JOB_HISTORY, T("Leyendo el historial..."), 0);
        break;
    case A_CLOUD:
        askUser(T("Usar la de la nube"), T("Usar la nube"), useCloud,
                T("La partida de esta consola se reemplazará por la de %s. Antes se guarda una copia en la SD."),
                cur()->st.device[0] ? cur()->st.device : T("la nube"));
        break;
    case A_LOCAL:
        askUser(T("Usar la de esta consola"), T("Usar esta"), useLocal,
                T("La de esta consola pasará a ser la principal y reemplazará a la de la nube. La otra queda en el historial."));
        break;
    case A_UNDO:
        askUser(T("Deshacer"), T("Deshacer"), useUndo, T("Se recupera la partida que había en esta consola antes de la última descarga."));
        break;
    case A_VERSION:
        if (g_app.row == 0) { say(COL_DIM, T("Esa es la partida actual.")); break; }
        s_pick = g_history[g_app.row].version;
        whenText(g_history[g_app.row].time, when, sizeof(when));
        askUser(T("Volver a esta partida"), T("Volver"), restorePicked,
                onlyOne() ? T("Esta consola volverá a la partida de %s, %s. La de ahora queda en el historial.") :
                T("Todos tus equipos pasarán a la partida de %s, %s. La de ahora queda en el historial."), g_history[g_app.row].device, when);
        break;
    case A_SERVER: go(S_SERVER); break;
    case A_KEEPSRV: s_pair.addr[0] = '\0'; lookAccount(); break;
    case A_WHO: pickWho(r->value); break;
    case A_NOTME:
        g_app.match = -1;
        g_app.row = 0;
        if (g_deviceCount < 3) openDesigns(); // there is no other one it could be
        break;
    case A_NEWONE: openDesigns(); break;
    case A_GITHUB: openGithub(false); break;
    case A_GHALL: openGithub(true); break;
    case A_GHPICK: pickRepo(&g_ghRepos[r->value]); break;
    case A_GHNEW:
    case A_GHGIVE: say(COL_DIM, T("Se hace en el teléfono o en el PC. Cuando termines, pasa a la siguiente opción.")); break;
    case A_GHAGAIN: startJob(JOB_GHREPOS, T("Consultando GitHub..."), 0); break;
    case A_SCAN: openScan(); break;
    case A_TYPE: typeServer(false); break;
    case A_CODE: typeServer(true); break;
    case A_ALLYES: pickOfficial(); break;
    case A_ALLNO: gamesNotAll(); beginPick(); break;
    case A_ALL: toggleAll(); break;
    case A_CONSOLE: openDesigns(); break;
    case A_TEST: startJob(JOB_TEST, T("Probando la conexión..."), 0); break;
    case A_AUTO: setAuto(); break;
    case A_LUMA: lumaTalk(); break;
    case A_REPORT: askReport(); break;
    case A_LIVE: toggleLive(); break;
    case A_MUSIC: toggleMusic(); break;
    case A_SOUND: toggleSound(); break;
    case A_LANG: go(S_LANG); break;
    case A_DEVICES: go(S_DEVICES); break;
    case A_DEVICE: askRemove(r->value); break;
    case A_LIGHT: go(S_LIGHT); g_app.row = LIGHT_MODES + g_app.light.color; break;
    case A_LIGHTMODE: saveLight((Light){g_app.light.color, r->value}); break;
    case A_LIGHTCOLOR: saveLight((Light){r->value, g_app.light.mode == LIGHT_NONE ? LIGHT_BREATH : g_app.light.mode}); break;
    case A_LANGSET:
        if (langSet(r->value)) go(S_SETTINGS);
        else say(COL_BAD, T("No se pudo guardar en la SD."));
        break;
    case A_CLOCK: go(S_CLOCK); break;
    case A_UPDATE: if (g_newVersion[0]) offerUpdate(); else lookForUpdate(true); break;
    case A_CLOCKSW: setCity(g_app.city >= 0 ? -1 : 0); break;
    case A_CITY: setCity(r->value); break;
    case A_CLOCKNOW:
        startJob(JOB_CLOCK, T("Conectando..."), 0); // Wi-Fi first; continues in jobDone
        break;
    case A_MODULE: if (moduleAsk(false)) g_app.busy = T("Arrancando el módulo..."); break;
    default: break;
    }
}

static void pollClock(void)
{
    u32 when;
    s32 off;
    bool ok;
    if (!s_clockWait) return;
    if (--s_clockWait % 30 != 0) return;
    if (clockLast(&when, &off, &ok)) {
        s_clockWait = 0;
        if (!when) say(COL_BAD, off == 1 ? T("El módulo del reloj no detecta la red wifi.") : T("Hay wifi, pero no ha respondido ningún servidor de hora."));
        else if (!ok) say(COL_BAD, T("La consola no ha permitido cambiar la hora."));
        else if (off > -2 && off < 2) say(COL_OK, T("La hora ya era correcta."));
        else say(COL_OK, off < 0 ? T("Hora ajustada. Iba %ld segundos adelantada.") : T("Hora ajustada. Iba %ld segundos atrasada."), off < 0 ? -off : off);
    } else if (!s_clockWait) say(COL_BAD, T("El módulo del reloj no ha respondido."));
    if (!s_clockWait) g_app.busy = NULL;
}

// ---- Controls ----

static bool inside(touchPosition t, int x, int y, int w, int h) { return t.px >= x && t.px < x + w && t.py >= y && t.py < y + h; }

static void inputAsk(u32 down, touchPosition tp)
{
    Ask *a = &g_app.ask;
    bool ok = (down & KEY_A) && a->yes, no = (down & KEY_B) || ((down & KEY_A) && !a->yes);
    if (down & (KEY_LEFT | KEY_RIGHT)) a->yes = (down & KEY_RIGHT) != 0;
    if (down & KEY_TOUCH) { ok = inside(tp, 164, 172, 124, 32); no = inside(tp, 32, 172, 124, 32); }
    if (!a->run) { ok = false; no = (down & (KEY_A | KEY_B)) || ((down & KEY_TOUCH) && inside(tp, 98, 172, 124, 32)); }
    if (!ok && !no) return;
    a->open = false;
    if (ok) a->run();
}

// What is heard comes from comparing before and after, not from each button: that way nothing is
// left out, and a button that does nothing makes no sound.
// Holding a button repeats it, faster after a while. By time: libctru counts frames.
static u32 repeated(u32 down, u32 held)
{
    static u32 keys;
    static u64 since, next;
    const u32 moves = KEY_UP | KEY_DOWN | KEY_LEFT | KEY_RIGHT | KEY_L | KEY_R;
    u64 t = osGetTime();
    down &= moves;
    if (down) { keys = down; since = t; next = t + 280; return down; }
    keys &= held;
    if (!keys || t < next) return 0;
    next = t + (t - since > 1100 ? 45 : 90);
    return keys;
}

typedef struct { Screen screen; bool ask, yes, homebrew, syncing, busy; u32 at; int on; } Spot;

static Spot spot(void)
{
    Screen s = g_app.screen;
    bool grid = s == S_HOME || s == S_PICK;
    Spot p = {s, g_app.ask.open, g_app.ask.yes, g_app.homebrew, g_app.syncing, g_app.busy != NULL,
              grid ? g_app.cursor : s == S_DESIGN ? g_app.dcursor : g_app.row, SW_NONE};
    if (grid) { if (cur()) p.on = (s == S_PICK ? cur()->pick : gamesChosen(cur())) ? SW_ON : SW_OFF; }
    else if (s != S_DESIGN && g_app.row < g_app.rowCount) p.on = s_rows[g_app.row].sw;
    return p;
}

static bool mainScreen(Screen s) { return s == S_HOME || s == S_NEWS || s == S_SETTINGS; }

static Snd heard(const Spot *was, u32 down)
{
    Spot is = spot();
    bool here = is.screen == was->screen, moved = is.at != was->at;
    if (s_said == COL_BAD) return SND_BAD;
    if (is.ask && !was->ask) return SND_ASK;
    if (is.ask) return is.yes != was->yes ? SND_MOVE1 : SND_NONE;
    if (here && !moved && is.on != was->on && is.on && was->on) return is.on == SW_ON ? SND_ON : SND_OFF;
    if (s_said == COL_WARN) return SND_WARN;
    if (is.syncing && !was->syncing) return SND_SYNC;
    if (!here && !(down & KEY_B)) return !mainScreen(is.screen) || !mainScreen(was->screen) ? SND_OPEN : down ? SND_TAB1 : SND_NONE; // the news open on their own
    if (!here) return SND_BACK;
    if (s_said == COL_OK) return SND_DONE;
    if (was->ask) return was->yes && !(down & KEY_B) ? SND_OPEN : SND_BACK;
    if (is.busy && !was->busy) return SND_OPEN;
    if (is.homebrew != was->homebrew) return SND_TAB1;
    return moved && !s_panned ? SND_MOVE1 : SND_NONE;
}

// ---- Lists with the finger ----
//
// Where there is something to scroll, touching doesn't choose until the finger is lifted: if it moves before that, the
// list goes with it, and when let go it carries on for a while and stops at a whole row.

typedef struct { int y0, h; u32 vis, rows, *top; } List;
static struct { bool held, moved; Screen screen; touchPosition from, last; float top, speed, pull; u32 to; } s_pan;

static List listHere(void)
{
    Screen s = g_app.screen;
    List none = {0};
    if (s == S_HOME || s == S_PICK) return (List){GAMES_Y - 3, GAMES_H, GRID_VIS, (sectionCount() + COLS - 1) / COLS, &g_app.gridTop};
    if (s == S_DESIGN) return (List){PICS_Y, PICS_H, GRID_VIS, (g_app.designCount + COLS - 1) / COLS, &g_app.dtop};
    if (s == S_LIGHT || s == S_GHCODE || s == S_SCAN) return none;
    return (List){rowsY(), ROW_H + 1, visibleRows(), g_app.rowCount, &g_app.rowTop};
}

static void panDrop(void) { s_pan.held = g_app.pan.on = g_app.press.on = false; }

// It has stopped at a row: if what was chosen is no longer in view, the closest one is.
static void panEnd(const List *l, u32 top)
{
    bool games = g_app.screen == S_HOME || g_app.screen == S_PICK, grid = games || g_app.screen == S_DESIGN;
    u32 *at = games ? &g_app.cursor : grid ? &g_app.dcursor : &g_app.row, base = games ? sectionStart() : 0, cols = grid ? COLS : 1;
    u32 n = games ? sectionCount() : grid ? g_app.designCount : g_app.rowCount, i = *at - base, row = i / cols;
    panDrop();
    *l->top = top;
    if (row < top) row = top;
    if (row >= top + l->vis) row = top + l->vis - 1;
    i = row * cols + i % cols;
    if (i >= n) i = n - 1;
    if (*at != base + i) { *at = base + i; s_panned = true; }
}

// Returns the buttons: a tap on a list arrives as such when the finger is lifted, and never if it was for moving it.
static u32 touchList(u32 down, u32 held, touchPosition *tp)
{
    List l = listHere();
    float dt = uiFrame(), last = l.rows > l.vis ? l.rows - l.vis : 0;
    s_panned = false;
    if (g_app.ask.open || g_app.busy || g_app.syncing || s_pan.screen != g_app.screen || last == 0) panDrop();
    s_pan.screen = g_app.screen;
    if (last == 0 || g_app.ask.open || g_app.busy || g_app.syncing) return down;
    if (g_app.pan.on && (down & ~KEY_TOUCH)) { // a button: it stops there
        float t = g_app.pan.top;
        panEnd(&l, t < 0 ? 0 : t > last ? last : t + 0.5f);
    }
    float left = g_app.pan.top - s_pan.to;
    bool still = !s_pan.held && left < 0.15f && left > -0.15f; // it can hardly be seen to move: for whoever touches, it has stopped
    if (g_app.pan.on && (down & KEY_TOUCH) && still) panEnd(&l, s_pan.to);
    if ((down & KEY_TOUCH) && tp->py >= l.y0 && tp->py < l.y0 + (int)l.vis * l.h) {
        s_pan.held = true;
        s_pan.moved = g_app.pan.on; // it was moving: this is for stopping it
        s_pan.from = s_pan.last = *tp;
        s_pan.top = g_app.pan.on ? g_app.pan.top : *l.top;
        s_pan.speed = 0;
        down &= ~KEY_TOUCH;
    } else if (s_pan.held && (held & KEY_TOUCH)) {
        int dy = tp->py - s_pan.from.py;
        if (!s_pan.moved && (dy > 6 || dy < -6)) { s_pan.moved = true; s_pan.from.py += dy > 0 ? 6 : -6; dy = tp->py - s_pan.from.py; }
        if (s_pan.moved) {
            float top = s_pan.top - (float)dy / l.h, now = (float)(s_pan.last.py - tp->py) / l.h / (dt > 0.001f ? dt : 0.001f);
            if (top < 0) top *= 0.35f; // past the end it resists
            if (top > last) top = last + (top - last) * 0.35f;
            g_app.pan.on = true;
            g_app.pan.top = top;
            s_pan.speed += (now - s_pan.speed) * (1 - expf(-dt * 25));
        }
        s_pan.last = *tp;
    } else if (s_pan.held) {
        s_pan.held = false;
        if (!s_pan.moved) { *tp = s_pan.from; down |= KEY_TOUCH; }
        else { // what is left of its speed takes it to a row; the quicker it goes, the longer it takes
            bool thrown = s_pan.speed > 2 || s_pan.speed < -2;
            s_pan.pull = thrown ? 6 : 14;
            float to = g_app.pan.top + (thrown ? s_pan.speed / s_pan.pull : 0);
            if (to < 0 || to > last) s_pan.pull = 10;
            s_pan.to = to < 0 ? 0 : to > last ? last : to + 0.5f;
        }
    }
    g_app.press.on = s_pan.held && !s_pan.moved;
    g_app.press.x = s_pan.from.px;
    g_app.press.y = s_pan.from.py;
    if (g_app.pan.on && !s_pan.held) {
        uiEase(&g_app.pan.top, s_pan.to, s_pan.pull);
        left = g_app.pan.top - s_pan.to;
        if (left < 0.02f && left > -0.02f) panEnd(&l, s_pan.to);
    }
    return down;
}

static bool inputNav(u32 down, touchPosition tp)
{
    if ((down & KEY_TOUCH) && tp.py >= NAV_Y) {
        if (tp.px < 80) go(S_HOME);
        else if (tp.px < 160) go(S_NEWS);
        else if (tp.px < 240) startSync();
        else go(S_SETTINGS);
        return true;
    }
    if (down & (KEY_ZL | KEY_ZR)) { // New 3DS
        static const Screen tabs[] = {S_HOME, S_NEWS, S_SETTINGS};
        int i = g_app.screen == S_NEWS ? 1 : g_app.screen == S_SETTINGS ? 2 : 0;
        go(tabs[(i + (down & KEY_ZR ? 1 : 2)) % 3]);
        return true;
    }
    if (down & KEY_SELECT) { go(g_app.screen == S_HOME ? S_NEWS : g_app.screen == S_NEWS ? S_SETTINGS : S_HOME); return true; }
    if ((down & KEY_Y) && g_app.screen != S_SETTINGS) { startSync(); return true; }
    return false;
}

// Moves the cursor over a grid. true if the tap was on what was already chosen.
static bool moveGrid(u32 rep, u32 down, touchPosition tp, u32 count, u32 *cursor, u32 *top, int y0, int h)
{
    s32 i = (s32)*cursor;
    bool open = false;
    if (!count) return false;
    s32 last = (s32)count - 1, col = i % COLS, bottom = last / COLS * COLS;
    // At the edges it goes round to the other side, but only with a new press: holding the button stops there.
    if (rep & KEY_LEFT) i = i ? i - 1 : down & KEY_LEFT ? last : 0;
    if (rep & KEY_RIGHT) i = i < last ? i + 1 : down & KEY_RIGHT ? 0 : last;
    if (rep & KEY_UP) i = i >= COLS ? i - COLS : down & KEY_UP ? bottom + col : i;
    if (rep & KEY_DOWN) i = i < bottom ? i + COLS : down & KEY_DOWN ? col : i;
    if (i > last) i = last;
    if ((down & KEY_TOUCH) && inside(tp, 5, y0 - 3, COLS * 61, GRID_VIS * h)) {
        u32 hit = (*top + (tp.py - y0 + 3) / h) * COLS + (tp.px - 5) / 61;
        if (hit < count) { open = hit == *cursor; i = (s32)hit; }
    }
    if (i != (s32)*cursor) g_app.status[0] = '\0';
    *cursor = i;
    if (g_app.pan.on) return open;
    if (*cursor / COLS < *top) *top = *cursor / COLS;
    if (*cursor / COLS >= *top + GRID_VIS) *top = *cursor / COLS - GRID_VIS + 1;
    return open;
}

static bool moveGames(u32 rep, u32 down, touchPosition tp)
{
    if (down & (KEY_L | KEY_R)) openSection(!g_app.homebrew); // there are only two: either button goes round
    if ((down & KEY_TOUCH) && tp.py < GAMES_Y - 3) { openSection(tp.px >= 160); return false; }
    u32 at = g_app.cursor - sectionStart();
    bool open = moveGrid(rep, down, tp, sectionCount(), &at, &g_app.gridTop, GAMES_Y, GAMES_H);
    g_app.cursor = sectionStart() + at;
    return open;
}

static void inputHome(u32 down, u32 rep, touchPosition tp)
{
    if (inputNav(down, tp)) return;
    bool open = moveGames(rep, down, tp);
    if (!cur()) return;
    if (down & KEY_X) toggleGame();
    else if (open || (down & KEY_A)) go(S_GAME);
}

static bool button(u32 down, touchPosition tp) { return (down & KEY_START) || ((down & KEY_TOUCH) && tp.py >= NAV_Y); }

static void inputPick(u32 down, u32 rep, touchPosition tp)
{
    if (button(down, tp)) { endPick(); return; }
    if (down & KEY_B) { leaveSetup(); return; }
    moveGames(rep, down, tp);
    bool hit = (down & KEY_A) || ((down & KEY_TOUCH) && inside(tp, 5, GAMES_Y - 3, COLS * 61, GRID_VIS * GAMES_H));
    if (hit && cur()) {
        Title *t = cur();
        if (t->cloud.selected && t->pick) say(COL_DIM, T("Ya se sincroniza en tu cuenta. Para quitarlo, hazlo después desde la lista de juegos."));
        else t->pick = !t->pick;
    }
    if (down & KEY_X) { // all those of the section with a save, or none
        bool all = true;
        u32 from = sectionStart(), to = from + sectionCount();
        for (u32 i = from; i < to; i++) if (g_titles[i].save == SAVE_YES || g_titles[i].cloud.version) all &= g_titles[i].pick;
        for (u32 i = from; i < to; i++)
            if (g_titles[i].save == SAVE_YES || g_titles[i].cloud.version) g_titles[i].pick = !all || g_titles[i].cloud.selected;
    }
}

static void inputDesign(u32 down, u32 rep, touchPosition tp)
{
    if (down & KEY_Y) { typeText(T("Nombre de esta consola"), g_app.name, g_app.name, sizeof(g_app.name)); return; }
    if (down & KEY_X) { g_app.allDesigns = !g_app.allDesigns; openDesigns(); return; }
    if (down & KEY_B) { if (g_app.setup) leaveSetup(); else go(S_SETTINGS); return; }
    bool open = moveGrid(rep, down, tp, g_app.designCount, &g_app.dcursor, &g_app.dtop, PICS_Y, PICS_H);
    if (open || (down & KEY_A) || button(down, tp)) saveDesign();
}

// What a switch does, once it has been seen to move. With another button, right away. true if it was done.
static bool endFlip(bool now)
{
    if (!s_flipping || (!now && osGetTime() - s_flipAt < 180)) return false;
    s_flipping = false;
    act(&s_flip);
    return true;
}

static void inputLight(u32 down, u32 rep, touchPosition tp)
{
    int i = g_app.row, x, y, w, h;
    if (down & KEY_B) { go(S_SETTINGS); return; }
    if (i < LIGHT_MODES) {
        if ((rep & KEY_LEFT) && i) i--;
        if ((rep & KEY_RIGHT) && i < LIGHT_MODES - 1) i++;
        if (rep & KEY_DOWN) i = LIGHT_MODES + (i * 3 + 1) / 2; // the colour that is below
    } else {
        int c = i - LIGHT_MODES;
        if ((rep & KEY_LEFT) && c) c--;
        if ((rep & KEY_RIGHT) && c < LIGHT_COLORS - 1) c++;
        i = LIGHT_MODES + c;
        if ((rep & KEY_DOWN) && c < 4) i += 4;
        if (rep & KEY_UP) i = c >= 4 ? i - 4 : (c * 2 + 1) / 3;
    }
    for (u32 t = 0; (down & KEY_TOUCH) && t < g_app.rowCount; t++) {
        lightCell(t, &x, &y, &w, &h);
        if (inside(tp, x, y, w, h)) { i = t; down |= KEY_A; }
    }
    g_app.row = i;
    if (down & KEY_A) act(&s_rows[i]);
}

static void inputRows(u32 down, u32 rep, touchPosition tp)
{
    static const Screen back[] = {S_HOME, S_HOME, S_GAME, S_HOME, S_HOME, S_SETTINGS, S_SETTINGS, S_SETTINGS, S_PICK, S_SETTINGS, S_ALL, S_SERVER, S_SERVER, S_SERVER, S_SERVER, S_SETTINGS, S_SETTINGS, S_SETTINGS};
    PER_SCREEN(back);
    Screen s = g_app.screen;
    u32 n = g_app.rowCount, vis = visibleRows();
    if ((s == S_SETTINGS || s == S_NEWS) && inputNav(down, tp)) return;
    if (s == S_MERGE && button(down, tp)) { finishSetup(); return; }
    if ((down & KEY_B) && (s == S_SERVER || s == S_ALL) && g_app.setup) { leaveSetup(); return; }
    if ((down & KEY_B) && s == S_MERGE && gamesAllOfficial()) { go(S_ALL); return; }
    if (down & KEY_B) { go(back[s]); return; }
    if ((down & KEY_Y) && s == S_GAME) { startSync(); return; }
    if (!n) return;
    if ((rep & KEY_UP) && g_app.row) g_app.row--;
    if ((rep & KEY_DOWN) && g_app.row + 1 < n) g_app.row++;
    if (rep & (KEY_L | KEY_LEFT)) g_app.row = g_app.row > vis ? g_app.row - vis : 0;
    if (rep & (KEY_R | KEY_RIGHT)) g_app.row = g_app.row + vis < n ? g_app.row + vis : n - 1;
    if (down & KEY_TOUCH) {
        int y0 = rowsY();
        u32 i = g_app.rowTop + (tp.py - y0) / (ROW_H + 1);
        if (tp.py < y0 || i >= n || i >= g_app.rowTop + vis) return;
        // In the history a single tap only chooses: going back must not happen by accident.
        if (s != S_HISTORY || i == g_app.row) down |= KEY_A;
        g_app.row = i;
    }
    if (s == S_HISTORY && (down & KEY_X)) {
        const SaveVersion *v = &g_history[g_app.row];
        Job j = {.kind = JOB_PIN, .cfg = g_cfg, .tid = cur()->id, .version = v->version, .on = !v->pinned};
        runJob(&j, T("Un momento..."));
    } else if (down & KEY_A) {
        Row r = s_rows[g_app.row];
        if (r.sw) { s_flip = r; s_flipAt = osGetTime(); s_flipping = true; } else act(&r);
    }
}

// What there is to read when opening. It is a lot of small files and the SD card may be slow, so it has its own thread
// and meanwhile the app is drawn as usual.
static struct { volatile bool done; bool ready, seen; s32 prio; } s_boot;
// Held while the app may be away: in the HOME menu, asleep or being closed. The sound can't be started then: it would be
// taken away from the HOME menu, which is left without it and misbehaving.
static LightLock s_away;
static void bootGames(u32 done, u32 total) { g_app.boot.goal = 0.1f + 0.6f * done / total; }
static void boot(void *arg)
{
    static const char *const dirs[] = {"sdmc:/luma", "sdmc:/luma/sysmodules", SD(SS_STATE_DIR), SD(SS_REQ_DIR), SD(SS_BACKUP_DIR), SD(SS_TMP_DIR), SD(SS_ICON_DIR)};
    (void)arg;
    for (u32 i = 0; i < sizeof(dirs) / sizeof(*dirs); i++) mkdir(dirs[i], 0777);
    dbLoad("romfs:/icondb.bin");
    bool listOk = gamesLoadSelection();
    int fresh = 0;
    if (s_boot.ready) {
        g_app.boot.goal = 0.1f;
        gamesLoad(bootGames);
        if (g_closing) goto end;
        if (listOk && s_boot.seen && (fresh = gamesSelectOfficial(false)) > 0) { gamesSort(); moduleReload(); }
        selectTitle(0);
    }
    g_app.boot.goal = 0.7f;
    if (g_paired) gamesLoadCloudFile();
    gamesLoadIcons();
    gamesLoadStates();
    if (g_closing) goto end;
    g_app.boot.goal = 0.8f;
    char about[64], old[64];
    old[0] = '\0';
    aboutText(about, sizeof(about));
    FILE *f = fopen(SD(SS_ABOUT_FILE), "r");
    if (f) { if (!fgets(old, sizeof(old), f)) old[0] = '\0'; fclose(f); }
    if (strcmp(old, about) != 0) writeAtomic(SD(SS_ABOUT_FILE), about, strlen(about));
    bool updated = moduleUpdate();
    moduleRefresh();
    g_app.city = clockCity();
    char light[32];
    f = fopen(SD(SS_LIGHT_FILE), "r");
    if (f) { g_app.light = lightParse(light, fread(light, 1, sizeof(light), f)); fclose(f); }
    gamesAllOfficial(); // these two are remembered
    s_live = access(SD(SS_NOLIVE_FILE), F_OK) != 0;
    if (updated) askUser(T("Falta reiniciar"), T("Reiniciar"), restart, T("Se ha actualizado la parte de Resume que funciona en segundo plano.\n\nHasta que reinicies la consola, seguirá en marcha la anterior."));
    else lumaChanged();
    g_app.boot.goal = 0.9f;
    if (!listOk || fresh < 0) say(COL_BAD, T("No se pudo leer la lista de juegos: revisa la SD."));
    else if (fresh) say(COL_OK, fresh == 1 ? T("Un juego nuevo que ya se sincroniza.") : T("%d juegos nuevos que ya se sincronizan."), fresh);
    svcSetThreadPriority(CUR_THREAD_HANDLE, s_boot.prio); // theirs depends on that of who starts them
    LightLock_Lock(&s_away);
    if (!g_closing) { musicStart(); soundStart(); }
    LightLock_Unlock(&s_away);
end:
    g_app.boot.goal = 1;
    s_boot.done = true;
}

int main(int argc, char **argv)
{
    updateInit(argc > 0 ? argv[0] : NULL);
    romfsInit();
    bool ready = s_boot.ready = uiInit(), open = ready;
    cfguInit();
    amInit();
    CFGU_GetSystemModel(&g_app.model);
    if (g_app.model > 5) g_app.model = 0;
    mkdir("sdmc:/3ds", 0777);
    mkdir(SD(SS_DIR), 0777);
    langInit();
    configLoad();
    s_boot.seen = g_paired && access(SD(SS_SEEN_FILE), F_OK) == 0;

    g_app.boot.on = true;
    g_app.boot.home = s_boot.seen;
    s_boot.prio = 0x30;
    svcGetThreadPriority(&s_boot.prio, CUR_THREAD_HANDLE);
    LightLock_Init(&s_away);
    Thread t = threadCreate(boot, NULL, 0x10000, s_boot.prio + 1, -2, false);
    if (!t) boot(NULL);
    while (!s_boot.done || (open && g_app.boot.shown < 1)) {
        if (open && LightLock_TryLock(&s_away) == 0) { // if not, the sound is being started: it can wait for a few frames
            if (!aptMainLoop()) { open = false; g_closing = true; }
            LightLock_Unlock(&s_away);
        }
        if (open) draw();
        else svcSleepThread(10 * 1000 * 1000LL);
    }
    if (t) { threadJoin(t, U64_MAX); threadFree(t); }
    g_app.boot.on = false;
    if (!open) {} // closed in the meantime
    else if (!s_boot.seen) { // not started or halfway
        g_app.setup = true;
        g_app.recovering = access(SD(SS_BACK_FILE), F_OK) == 0;
        g_app.screen = S_SERVER; // without go(): anything to be said stays
    }
    else refreshAccount(NULL);

    while (open && aptMainLoop()) {
        Job j;
        u64 id;
        touchPosition tp = {0};
        hidScanInput();
        Spot was = spot();
        u32 down = hidKeysDown(), rep = repeated(down, hidKeysHeld());
        if (hidKeysHeld() & KEY_TOUCH) hidTouchRead(&tp);
        pollSync();
        pollClock();
        pollScan();
        if (jobFinished(&j)) {
            Job next = s_queued;
            s_queued.kind = JOB_NONE;
            jobDone(&j);
            if (next.kind != JOB_NONE) { runJob(&next, s_queuedText); }
        }
        if (s_quit) break;
        if (s_lookUp && !jobRunning() && !g_app.busy && !g_app.syncing && !g_app.ask.open) lookForUpdate(false);
        if (s_icons && !jobRunning() && !g_app.busy && !g_app.syncing) syncIcons();
        if (jobIcon(&id)) gamesIconHere(id);
        else if (!gamesNextIcon() && s_iconsAsk) { s_iconsAsk = false; s_icons = gamesIconsMissing(); } // one per frame, so as not to stop
        buildRows();
        down = touchList(down, hidKeysHeld(), &tp);
        g_app.tapped = (down & KEY_TOUCH) != 0;
        if (g_app.syncing) {
            bool asked = g_app.ask.open;
            if (asked) inputAsk(down, tp);
            holdCancel(asked ? 0 : down, hidKeysHeld(), tp);
        }
        else if (!g_app.busy) {
            Screen s = g_app.screen;
            if (endFlip(down) && (g_app.ask.open || g_app.screen != s)) {} // the button was meant for what was there before
            else if (g_app.ask.open) inputAsk(down, tp);
            else if (s == S_GHCODE) { if (down & (KEY_B | KEY_TOUCH)) { jobCancel(); go(S_SERVER); } }
            else if (s == S_SCAN) { if (down & (KEY_B | KEY_TOUCH)) closeScan(); }
            else if (s == S_PICK) inputPick(down, rep, tp);
            else if (s == S_DESIGN) inputDesign(down, rep, tp);
            else if ((down & KEY_START) && s != S_MERGE) break;
            else if (s == S_HOME) inputHome(down, rep, tp);
            else if (s == S_LIGHT) inputLight(down, rep, tp);
            else inputRows(down, rep, tp);
            buildRows();
        }
        soundPlay(heard(&was, down));
        s_said = 0;
        showLight();
        storeLight(false);
        draw();
    }

    endFlip(true);
    go(S_HOME);
    showLight();
    storeLight(true);
    musicStop();
    soundStop();
    scanStop();
    jobCancel();
    jobWait();
    netRelease();
    // If forced to close in the middle of a write, wait for the module to finish.
    if (g_app.syncing) moduleStop();
    for (int i = 0; g_app.syncing && i < 600; i++) { pollSync(); svcSleepThread(100 * 1000 * 1000LL); }
    gamesFree();
    amExit();
    cfguExit();
    uiExit();
    romfsExit();
    updateFinish();
    return 0;
}
