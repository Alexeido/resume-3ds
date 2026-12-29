// Resume - app. Aqui: que se puede hacer en cada pantalla. El dibujo esta en
// screens.c; lo demas, en games, cloud, module y ui.
#include "app.h"
#include "ghapp.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

App g_app = {.city = -1};
const Row *g_rowsView;
static Row s_rows[MAX_ROWS];

static u64 s_syncStart;
static u32 s_pick;                 // version elegida en el historial
static SsConfig s_newCfg;          // direccion nueva, aun sin guardar
static Job s_queued;               // esperando a que acabe la que esta en segundo plano
static const char *s_queuedText;
static bool s_firstLook = true;    // la primera respuesta de la cuenta: toca ensenar novedades
static bool s_offerAuto;
static u32 s_clockWait;            // fotogramas que se espera al reloj
static Job s_pair;                 // servidor nuevo: direccion y codigo, a falta del nombre
#define SYNC_LONG 90               // segundos; a partir de ahi se puede dejar

void say(u32 color, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_app.status, sizeof(g_app.status), fmt, ap);
    va_end(ap);
    g_app.statusColor = color;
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
    a->run = run;
    a->open = true;
    a->yes = false;
}

Title *cur(void) { return g_app.cursor < g_count ? &g_titles[g_app.cursor] : NULL; }
static void go(Screen s)
{
    g_app.screen = s;
    g_app.row = g_app.rowTop = 0;
    g_app.status[0] = '\0';
    if (s == S_NEWS) g_app.newsSeen = true;
    if (s != S_SCAN) scanStop();
    // En un conflicto, el cursor empieza en la recomendada.
    if (s == S_GAME && cur() && gamesChosen(cur()) && ssIsConflict(cur()->st.status) && gamesNewest(cur()) == KEEP_LOCAL) g_app.row = 1;
}
static int myDesign(void) { return g_me >= 0 ? g_devices[g_me].design : -1; }

// ---- Servidor ----

static const char *whyNot(const Job *j) { return j->why[0] ? j->why : ssResultText(j->result); }

static void runJob(const Job *j, const char *busy)
{
    if (jobRunning()) { s_queued = *j; s_queuedText = busy; }
    else if (!jobStart(j)) { say(COL_BAD, "No hay memoria para conectar."); free(j->library); return; }
    g_app.busy = busy; // NULL: en segundo plano, se puede seguir usando la app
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
    if (!g_paired || (jobRunning() && !busy)) return;
    Job j = {.kind = JOB_OVERVIEW, .cfg = g_cfg, .library = gamesLibrary()};
    if (j.library) runJob(&j, busy);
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

static void defaultName(char *out, size_t cap)
{
    static const char *const models[] = {"3DS", "3DS XL", "New 3DS", "2DS", "New 3DS XL", "New 2DS XL"};
    u16 raw[0x10] = {0};
    u8 user[0x20] = {0};
    CFGU_GetConfigInfoBlk2(0x1C, 0x000A0000, raw);
    raw[10] = 0;
    ssize_t n = utf16_to_utf8(user, raw, sizeof(user) - 1);
    if (n < 0 || n > (ssize_t)sizeof(user) - 1) user[0] = 0;
    snprintf(out, cap, "%s%s%s", user, user[0] ? " " : "", models[g_app.model]);
}

// ---- Que servidor: con el QR de su web o escribiendo ----

static void askName(void)
{
    if (g_me >= 0) snprintf(g_app.name, sizeof(g_app.name), "%s", g_devices[g_me].name);
    else if (!g_app.name[0]) defaultName(g_app.name, sizeof(g_app.name));
    go(S_NAME);
}

static void saveAddress(void)
{
    if (!configSave(&s_newCfg)) { say(COL_BAD, "No se pudo guardar en la SD."); return; }
    configLoad();
    moduleReload();
    s_pair.addr[0] = '\0'; // sigue siendo la misma consola: no hay que emparejar
    if (g_app.setup) askName(); else go(S_SETTINGS);
    say(COL_OK, "Servidor guardado.");
}

static void needCode(void)
{
    if (!s_pair.code[0] && !typeText("Código que da la web del servidor", "", s_pair.code, sizeof(s_pair.code))) return;
    askName();
}

// Con la direccion en s_pair.addr. Si la consola ya esta emparejada, primero se prueba si
// es el mismo servidor en otro sitio (de la red de casa al tunel): entonces no hace falta codigo.
static void useServer(void)
{
    SsConfig c;
    if (!ssParseAddress(s_pair.addr, &c)) { say(COL_BAD, "Esa dirección no es válida."); return; }
    if (!g_paired) { needCode(); return; }
    s_newCfg = g_cfg;
    ssParseAddress(s_pair.addr, &s_newCfg);
    Job j = {.kind = JOB_TEST, .cfg = s_newCfg, .on = 1}; // on: es una direccion nueva
    runJob(&j, "Probando el servidor...");
}

static void typeServer(bool newPair)
{
    char addr[96] = "", text[96];
    if (g_paired) ssFormatAddress(&g_cfg, addr, sizeof(addr));
    if (!typeText("Dirección, p. ej. saves.midominio.com", addr, text, sizeof(text))) return;
    memset(&s_pair, 0, sizeof(s_pair));
    strcpy(s_pair.addr, text);
    SsConfig c;
    if (newPair && ssParseAddress(text, &c)) needCode(); else useServer();
}

// ---- GitHub: un codigo que se escribe en el movil, y un repositorio ----

static void openGithub(bool all)
{
    memset(&s_pair, 0, sizeof(s_pair));
    Job j = {.kind = JOB_GHLOGIN, .on = all};
    if (g_paired) j.cfg = g_cfg;
    if (jobRunning()) { say(COL_WARN, "Un momento, que acabe lo anterior."); return; }
    go(S_GHCODE);
    runJob(&j, NULL); // la pantalla sigue viva: hay que poder leer el codigo y volver
}

static void joinRepo(void)
{
    s_pair.kind = JOB_GHJOIN;
    s_pair.cfg = g_cfg;
    if (!g_paired) s_pair.cfg.repo[0] = '\0';
    snprintf(s_pair.name, sizeof(s_pair.name), "%s", g_app.name[0] || g_me < 0 ? g_app.name : g_devices[g_me].name);
    runJob(&s_pair, "Preparando el repositorio...");
}

static void pickRepo(const GhRepo *r)
{
    if (!r->closed) { say(COL_WARN, "Ese repositorio es público y cualquiera vería tus partidas. Hazlo privado en GitHub o usa otro."); return; }
    s_pair.repo = *r;
    strcpy(s_pair.addr, "github");
    if (g_paired && strcmp(g_cfg.repo, r->name) == 0 && !g_app.setup) joinRepo(); // solo era volver a entrar
    else askName();
}

static void reposDone(const Job *j)
{
    u32 good = 0, which = 0;
    if (j->result == SS_CANCELLED) return;
    if (j->result != SS_OK || j->status != 200) {
        go(S_SERVER);
        if (j->result != SS_OK) say(COL_BAD, "No se pudo entrar en GitHub: %s.", whyNot(j));
        else if (j->status == 301) say(COL_WARN, "Le has cambiado el nombre al repositorio. Ponle otra vez el de antes.");
        else if (j->status == 403) say(COL_WARN, "Has dicho que no en GitHub. Prueba otra vez si ha sido sin querer.");
        else say(COL_WARN, "El código ha caducado sin usarse. Pide otro.");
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
    if (j->kind == JOB_GHREPOS && !good) say(COL_WARN, "Todavía no hay ningún repositorio privado con permiso.");
}

static void openScan(void)
{
    go(S_SCAN);
    if (scanStart()) { aptSetHomeAllowed(false); return; } // la camara no aguanta que la app se pare
    go(S_SERVER);
    say(COL_BAD, "No hay memoria para la cámara. Escribe la dirección.");
}

static void closeScan(void)
{
    go(S_SERVER); // para la camara
    aptSetHomeAllowed(true);
}

// El QR de la web dice "savesync:DIRECCION#CODIGO". Vale tambien una direccion suelta.
static void pollScan(void)
{
    char text[200];
    if (g_app.screen != S_SCAN) return;
    if (scanError()) {
        Result r = scanError();
        closeScan();
        say(COL_BAD, "La cámara no arranca (0x%08lX). Escribe la dirección.", (u32)r);
        return;
    }
    if (!scanGot(text, sizeof(text))) return;
    bool ours = strncmp(text, "savesync:", 9) == 0;
    char *addr = ours ? text + 9 : text, *code = strchr(addr, '#');
    if (code) *code++ = '\0';
    SsConfig c;
    if ((!ours && strncmp(text, "http", 4) != 0) || strlen(addr) >= sizeof(s_pair.addr) || !ssParseAddress(addr, &c)) {
        say(COL_WARN, "Ese código no es de Resume. Usa el que sale en la web de tu servidor.");
        return;
    }
    memset(&s_pair, 0, sizeof(s_pair));
    strcpy(s_pair.addr, addr);
    if (ours && code) snprintf(s_pair.code, sizeof(s_pair.code), "%s", code);
    closeScan();
    useServer();
}

static void nameDone(void);

// ---- Que consola es esta ----

static void openDesigns(void)
{
    static const u8 family[] = {0, 0, 1, 0, 1, 1}; // New o no
    int now = myDesign();
    go(S_DESIGN);
    if (g_me >= 0) snprintf(g_app.name, sizeof(g_app.name), "%s", g_devices[g_me].name);
    else if (!g_app.name[0]) defaultName(g_app.name, sizeof(g_app.name));
    // Primero las de este modelo exacto, luego el resto de su familia y, si se pide, todas.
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
    runJob(&j, "Guardando...");
}

// Ya hay servidor y nombre: emparejar si hace falta y seguir con el dibujo.
static void nameDone(void)
{
    if (!s_pair.addr[0]) { openDesigns(); return; }
    if (s_pair.repo.name[0]) { joinRepo(); return; }
    s_pair.kind = JOB_PAIR;
    snprintf(s_pair.name, sizeof(s_pair.name), "%s", g_app.name);
    runJob(&s_pair, "Emparejando...");
}

// ---- Sincronizar ----

static void startSync(void)
{
    if (!g_paired) { say(COL_WARN, "Primero elige dónde guardar las partidas, en Ajustes."); return; }
    if (!moduleAsk(true)) { say(COL_BAD, "Todavía está con lo anterior. Prueba en un momento."); return; }
    g_app.syncing = true;
    s_syncStart = osGetTime();
    aptSetHomeAllowed(false); // mientras se escribe una partida no se puede abrir su juego
    g_app.status[0] = '\0';
}

static void setAuto(void)
{
    char msg[200] = "";
    bool ok = moduleSetAuto(msg, sizeof(msg));
    say(ok ? COL_OK : COL_BAD, "%s", msg);
}

static void pollSync(void)
{
    ModReply r;
    ModState st = modulePoll(&r);
    if (g_app.syncing) g_app.syncSecs = (u32)((osGetTime() - s_syncStart) / 1000);
    if (st != MOD_DONE && st != MOD_STUCK) return;
    if (st == MOD_DONE) moduleRefresh();
    if (!r.sync || !g_app.syncing) { // solo arrancarlo, o una vuelta que se dejo a medias
        if (r.sync) return;
        g_app.busy = NULL;
        say(r.ok ? COL_OK : COL_BAD, "%s", r.msg);
        return;
    }
    g_app.syncing = false;
    aptSetHomeAllowed(true);
    gamesLoadSelection();
    gamesLoadStates();
    u32 conflicts = 0, chosen = 0, none = 0, open = 0;
    for (u32 i = 0; i < g_count; i++) {
        const Title *t = &g_titles[i];
        if (!gamesChosen(t)) continue;
        chosen++;
        if (!t->installed) continue;
        conflicts += ssIsConflict(t->st.status);
        open += t->st.status == ST_NOSAVE;
        none += t->st.status == ST_NONE;
    }
    if (!r.ok) say(COL_BAD, "%s", r.msg);
    else if (r.result != SS_OK) say(COL_BAD, "No terminó: %s.", ssResultText(r.result));
    else if (conflicts) say(COL_WARN, "Hay %lu juego(s) con dos partidas distintas. Ábrelos con A y elige una.", conflicts);
    else if (!chosen) say(COL_WARN, "No hay ningún juego marcado. Márcalos con X.");
    else if (open) say(COL_WARN, "En %lu juego(s) no se ha podido crear la partida. Ábrelos una vez y vuelve a sincronizar.", open);
    else if (none) say(COL_OK, "Hecho. %lu juego(s) aún no tienen partida: se subirá cuando la haya.", none);
    else say(COL_OK, "Todo sincronizado.");
    if (g_app.screen == S_HISTORY) startJob(JOB_HISTORY, "Leyendo el historial...", 0);
    else refreshAccount(NULL);
    if (s_offerAuto && !g_autoOn)
        askUser("Que funcione solo", "Activar", setAuto,
                "Con el arranque automático, las partidas se bajan al encender y se suben al cerrar cada juego, sin abrir esta app.");
    s_offerAuto = false;
}

// Si la vuelta no acaba nunca, que se pueda salir. Al cerrar la sesion el modulo deja de
// escribir, y lo que quede a medias lo termina en la siguiente.
static void leaveSync(void)
{
    moduleLeave();
    g_app.syncing = false;
    aptSetHomeAllowed(true);
    say(COL_WARN, "Se ha dejado a medias. No se pierde nada: se terminará en la próxima.");
}

// Deja la peticion en la SD; el modulo la atiende en la siguiente vuelta.
static bool writeRequest(const Title *t, const char *fmt, u32 version)
{
    char path[80], what[32];
    snprintf(what, sizeof(what), fmt, version);
    ssGamePath(path, sizeof(path), SD(SS_REQ_DIR), t->id, ".txt");
    if (writeAtomic(path, what, strlen(what))) return true;
    say(COL_BAD, "No se pudo escribir en la SD.");
    return false;
}

static void useCloud(void) { if (writeRequest(cur(), "cloud %lu", cur()->st.remote)) startSync(); }
static void useLocal(void) { if (writeRequest(cur(), "local %lu", cur()->st.remote)) startSync(); }
static void useUndo(void)  { if (writeRequest(cur(), "undo", 0)) startSync(); }

// ---- Primera configuracion: dibujo -> juegos -> que partida se queda ----

static bool needsChoice(const Title *t)
{
    return t->pick && t->installed && t->save != SAVE_NO && t->cloud.version && t->st.status != ST_OK;
}

static void beginPick(void)
{
    for (u32 i = 0; i < g_count; i++) g_titles[i].pick = gamesChosen(&g_titles[i]) || g_titles[i].cloud.selected;
    gamesSort();
    g_app.cursor = g_app.gridTop = 0;
    go(S_PICK);
}

// Se puede dejar para otro dia: al abrir la app vuelve a salir mientras no exista seen.txt.
static void leaveSetup(void)
{
    for (u32 i = 0; i < g_count; i++) g_titles[i].pick = false;
    g_app.setup = false;
    gamesSort();
    go(S_HOME);
    say(COL_DIM, "La configuración queda para la próxima vez que abras la app.");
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
    newsUpdate(); // crea seen.txt: la configuracion esta hecha
    go(S_HOME);
    if (!ok) { say(COL_BAD, "No se pudo escribir en la SD."); return; }
    s_offerAuto = true;
    startSync();
}

static void endPick(void)
{
    u32 choices = 0;
    gamesLoadSelection();
    for (u32 i = 0; i < g_count; i++) if (g_titles[i].pick) ssListAdd(&g_sel, g_titles[i].id);
    if (!gamesSaveSelection()) { say(COL_BAD, "No se pudo guardar la lista en la SD."); return; }
    gamesLoadStates();
    for (u32 i = 0; i < g_count; i++) {
        Title *t = &g_titles[i];
        if (!needsChoice(t)) continue;
        choices++;
        t->keep = gamesNewest(t) == KEEP_LOCAL ? KEEP_LOCAL : KEEP_CLOUD;
    }
    if (choices) go(S_MERGE); else finishSetup();
}

// ---- Fin de cada trabajo ----

static void accountDone(const Job *j)
{
    u64 keep = cur() ? cur()->id : 0;
    g_app.offline = j->result == SS_OK ? 0 : j->result == SS_ERR_AUTH ? 2 : 1;
    if (j->result == SS_ERR_AUTH && !g_app.setup) {
        say(COL_BAD, g_cfg.repo[0] ? "GitHub ya no deja entrar a esta consola, o falta el repositorio. Ve a Ajustes, Servidor, GitHub." :
            "Tu servidor ya no reconoce esta consola. Ve a Ajustes, Servidor.");
        return;
    }
    if (j->result != SS_OK) {
        if (g_app.setup) { say(COL_BAD, "No se pudo leer tu cuenta: %s.", whyNot(j)); beginPick(); }
        return;
    }
    if (!gamesMerge(g_overview, g_overviewLen)) say(COL_BAD, "La nube ha contestado algo que no se entiende.");
    gamesLoadStates();
    for (u32 i = 0; i < g_count; i++) if (g_titles[i].id == keep) g_app.cursor = i;
    if (g_app.cursor >= g_count) g_app.cursor = 0;
    if (g_app.setup) { s_firstLook = false; beginPick(); return; }
    if (!s_firstLook) return;
    s_firstLook = false;
    newsUpdate();
    if (g_newsCount && g_app.screen == S_HOME && !g_app.ask.open) go(S_NEWS);
}

static void jobDone(const Job *j)
{
    char addr[96];
    g_app.busy = NULL;
    if (j->kind == JOB_OVERVIEW) { accountDone(j); return; }
    if (j->kind == JOB_GHLOGIN || j->kind == JOB_GHREPOS) { reposDone(j); return; }
    if (j->kind == JOB_GHJOIN && j->result == SS_OK && g_paired && !g_app.setup && strcmp(j->cfg.device, g_cfg.device) == 0) {
        if (!configSave(&j->cfg)) { say(COL_BAD, "No se pudo guardar en la SD."); return; }
        s_pair.addr[0] = '\0';
        go(S_SETTINGS);
        moduleReload();
        refreshAccount(NULL);
        say(COL_OK, "Conectada otra vez con GitHub.");
        return;
    }
    if (j->kind == JOB_PAIR || j->kind == JOB_GHJOIN) {
        if (j->result != SS_OK) go(S_SERVER);
        if (j->result != SS_OK && j->kind == JOB_GHJOIN) { say(COL_BAD, "No se pudo usar ese repositorio: %s.", whyNot(j)); return; }
        if (j->result == SS_ERR_AUTH) { say(COL_BAD, "El código ha caducado o ya se ha usado. Pulsa otra vez \"Emparejar una consola\" en la web."); return; }
        if (j->result != SS_OK) { say(COL_BAD, "No se pudo emparejar: %s.", whyNot(j)); return; }
        if (!configSave(&j->cfg)) { say(COL_BAD, "No se pudo guardar en la SD."); return; }
        remove(SD(SS_CLOUD_FILE)); // era de la cuenta anterior
        remove(SD(SS_SEEN_FILE));
        configLoad();
        gamesLoadStates();
        moduleReload();
        s_pair.addr[0] = '\0';
        g_me = -1;
        g_app.setup = true;
        openDesigns();
        return;
    }
    if (j->result != SS_OK) {
        if (j->kind == JOB_TEST && j->on && j->result == SS_ERR_AUTH) needCode(); // es otro servidor
        else if (j->kind == JOB_TEST && j->on) {
            ssFormatAddress(&s_newCfg, addr, sizeof(addr));
            askUser("No ha funcionado", "Guardar igual", saveAddress, "%s: %s.\n\n¿Guardar esta dirección de todas formas?",
                    addr, whyNot(j));
        } else say(COL_BAD, "No se pudo: %s.", whyNot(j));
        if (j->kind == JOB_HISTORY && g_app.screen == S_HISTORY && !g_historyCount) g_app.screen = S_GAME;
        return;
    }
    switch (j->kind) {
    case JOB_ME:
        if (j->status != 200) { say(COL_BAD, "No se ha aceptado ese nombre."); break; }
        if (!g_app.setup) go(S_SETTINGS);
        refreshAccount(g_app.setup ? "Buscando tus juegos..." : "Guardando...");
        break;
    case JOB_CLOCK: {
        char msg[200] = "";
        if (clockNow(msg, sizeof(msg))) { s_clockWait = 60 * 40; g_app.busy = "Poniendo en hora..."; }
        else say(COL_BAD, "%s", msg);
        break;
    }
    case JOB_TEST:
        if (j->on) saveAddress();
        else say(COL_OK, "Conexión correcta. Usuario: %s.", j->user);
        break;
    case JOB_RESTORE:
        if (j->status == 200) {
            if (writeRequest(cur(), "cloud %lu", j->made)) startSync();
            // Sin modulo la peticion queda en la SD, y la nube ya ha cambiado: que se vea.
            if (!g_app.syncing) startJob(JOB_HISTORY, "Leyendo el historial...", 0);
        } else {
            say(COL_WARN, "La nube ha cambiado mientras tanto. Mira la lista otra vez.");
            startJob(JOB_HISTORY, "Leyendo el historial...", 0);
        }
        break;
    case JOB_PIN:
        if (j->status != 200) say(COL_BAD, "Ya hay demasiadas partidas fijadas en este juego.");
        break;
    default:
        if (j->status != 200) { g_historyCount = 0; say(COL_BAD, "La nube no conoce este juego."); }
    }
}

// ---- Filas de cada lista ----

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
        add(A_CLOUD, I_CLOUD, COL_WARN, "Usar la de la nube");
        add(A_LOCAL, I_CONSOLE, COL_WARN, "Usar la de esta consola");
    }
    r = add(A_TOGGLE, I_SYNC, COL_MAIN, "Sincronizar este juego");
    snprintf(r->sub, sizeof(r->sub), "En todas tus consolas");
    r->sw = on ? SW_ON : SW_OFF;
    if (g_paired && (t->cloud.version || t->st.remote)) {
        r = add(A_HISTORY, I_CLOCK, COL_MAIN, "Historial de partidas");
        snprintf(r->sub, sizeof(r->sub), "Volver a un punto anterior");
    }
    if (on && t->st.backups) {
        r = add(A_UNDO, I_UNDO, COL_MAIN, "Deshacer la última descarga");
        snprintf(r->sub, sizeof(r->sub), "Recupera la copia guardada en la SD");
    }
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
        if (i == 0) r->pill = "Actual";
    }
}

static void rowsNews(void)
{
    char when[40];
    for (u32 i = 0; i < g_newsCount; i++) {
        const News *n = &g_news[i];
        const Title *t = n->tid ? gamesFind(n->tid) : NULL;
        if (n->tid && !t) continue;
        Row *r = add(t ? A_OPEN : A_NONE, I_GAME, COL_MAIN, t ? t->name : g_devices[n->device].name);
        r->tid = n->tid;
        if (!t) {
            r->design = g_devices[n->device].design;
            snprintf(r->sub, sizeof(r->sub), "Consola nueva en tu cuenta");
            continue;
        }
        r->game = t;
        whenText(t->cloud.saved ? t->cloud.saved : t->cloud.created, when, sizeof(when));
        if (ssIsConflict(t->st.status)) { snprintf(r->sub, sizeof(r->sub), "Dos partidas distintas: elige una"); r->pill = "Elegir"; }
        else {
            snprintf(r->sub, sizeof(r->sub), "De %s, %s", t->cloud.device, when);
            r->pill = !t->installed ? "En la nube" : t->st.base >= t->cloud.version ? "Ya está" : "Por bajar";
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
        snprintf(r->sub, sizeof(r->sub), "Se queda la de %s", t->keep == KEEP_LOCAL ? "esta consola" : t->cloud.device);
        r->pill = t->keep == KEEP_LOCAL ? "Aquí" : "Nube";
    }
}

static void rowsServer(void)
{
    Row *r;
    if (g_paired && g_app.setup) {
        r = add(A_KEEPSRV, I_CHECK, COL_OK, "Seguir como está");
        ssFormatAddress(&g_cfg, r->sub, sizeof(r->sub));
    }
    if (GH_CLIENT[0]) {
        r = add(A_GITHUB, I_CLOUD, COL_MAIN, "GitHub, un repositorio");
        snprintf(r->sub, sizeof(r->sub), "Lo creas tú, y solo se entra en ese");
    }
    if (GH_OAUTH[0]) {
        r = add(A_GHALL, I_CLOUD, COL_MAIN, "GitHub automático");
        snprintf(r->sub, sizeof(r->sub), "Entras con el móvil y se hace solo");
    }
    r = add(A_SCAN, I_QR, COL_MAIN, GH_ANY ? "Mi servidor, con el código QR" : "Escanear el código QR");
    snprintf(r->sub, sizeof(r->sub), "El que sale en su web, con la cámara");
    r = add(A_TYPE, I_PEN, COL_MAIN, GH_ANY ? "Mi servidor, escribiéndolo" : "Escribir la dirección");
    snprintf(r->sub, sizeof(r->sub), "Por ejemplo, saves.midominio.com");
    if (!g_paired || g_cfg.repo[0]) return;
    r = add(A_CODE, I_LINK, COL_MAIN, "Emparejar con un código nuevo");
    snprintf(r->sub, sizeof(r->sub), "Si has quitado esta consola en la web");
}

static void rowsRepo(void)
{
    for (u32 i = 0; i < g_ghRepoCount; i++) {
        Row *r = add(A_GHPICK, I_CLOUD, g_ghRepos[i].closed ? COL_OK : COL_DIM, g_ghRepos[i].name);
        snprintf(r->sub, sizeof(r->sub), g_ghRepos[i].closed ? "Guardar aquí las partidas" : "No sirve: lo puede ver cualquiera");
        r->pill = g_ghRepos[i].closed ? "Privado" : "Público";
        r->value = (int)i;
    }
    Row *r = add(A_GHNEW, I_QR, COL_MAIN, g_ghRepoCount ? "Crear otro repositorio" : "1. Crea un repositorio");
    snprintf(r->sub, sizeof(r->sub), "Escanea el QR de arriba con el móvil");
    r = add(A_GHGIVE, I_QR, COL_MAIN, g_ghRepoCount ? "Dar permiso a otro" : "2. Dale permiso a Resume");
    snprintf(r->sub, sizeof(r->sub), "Solo a ese repositorio, con el otro QR");
    r = add(A_GHAGAIN, I_CHECK, COL_OK, g_ghRepoCount ? "Ya está: buscar otra vez" : "3. Ya está");
}

static void rowsName(void)
{
    Row *r = add(A_NAMEOK, I_CHECK, COL_OK, g_app.name);
    snprintf(r->sub, sizeof(r->sub), "Usar este nombre");
    add(A_NAMETYPE, I_PEN, COL_MAIN, "Escribir otro");
}

static void rowsSettings(void)
{
    Row *r = add(A_SERVER, I_SERVER, COL_MAIN, "Servidor");
    if (g_paired) ssFormatAddress(&g_cfg, r->sub, sizeof(r->sub));
    else snprintf(r->sub, sizeof(r->sub), GH_ANY ? "GitHub o uno tuyo" : "Con un código QR o escribiéndolo");
    if (g_paired) {
        r = add(A_CONSOLE, I_CONSOLE, COL_MAIN, "Esta consola");
        r->design = myDesign();
        snprintf(r->sub, sizeof(r->sub), "%s", g_me >= 0 ? g_devices[g_me].name : "Nombre y dibujo");
    }
    r = add(A_AUTO, I_POWER, COL_MAIN, "Arranque automático");
    snprintf(r->sub, sizeof(r->sub), "Sincroniza sin abrir esta app");
    r->sw = g_autoOn ? SW_ON : SW_OFF;
    r = add(A_CLOCK, I_CLOCK, COL_MAIN, "Reloj");
    snprintf(r->sub, sizeof(r->sub), "%s", g_app.city >= 0 ? tzCities[g_app.city].name : "Poner la consola en hora sola");
    if (g_paired) add(A_TEST, I_CLOUD, COL_MAIN, "Probar la conexión");
    r = add(A_MODULE, I_SYNC, COL_MAIN, "Módulo de sincronización");
    snprintf(r->sub, sizeof(r->sub), g_running ? "Funcionando" : "Parado. Pulsa A para arrancarlo");
}

static void rowsClock(void)
{
    Row *r = add(A_CLOCKSW, I_CLOCK, COL_MAIN, "Poner en hora al encender");
    r->sw = g_app.city >= 0 ? SW_ON : SW_OFF;
    if (g_app.city >= 0) add(A_CLOCKNOW, I_SYNC, COL_MAIN, "Poner en hora ahora");
    for (int i = 0; i < tzCount; i++) {
        r = add(A_CITY, I_PIN, i == g_app.city ? COL_MAIN : COL_DIM, tzCities[i].name);
        r->value = i;
        if (i == g_app.city) r->pill = "Elegida";
    }
}

u32 visibleRows(void) { return g_app.screen == S_MERGE ? 4 : 5; }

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
    case S_SERVER: rowsServer(); break;
    case S_NAME: rowsName(); break;
    case S_GHREPO: rowsRepo(); break;
    default: break;
    }
    u32 n = g_app.rowCount, vis = visibleRows();
    if (g_app.row >= n) g_app.row = n ? n - 1 : 0;
    if (g_app.row < g_app.rowTop) g_app.rowTop = g_app.row;
    if (g_app.row >= g_app.rowTop + vis) g_app.rowTop = g_app.row - vis + 1;
    if (g_app.rowTop + vis > n) g_app.rowTop = n > vis ? n - vis : 0;
    g_rowsView = s_rows;
}

// ---- Lo que hace cada fila ----

static void restorePicked(void) { startJob(JOB_RESTORE, "Recuperando la partida...", s_pick); }

static void toggleGame(void)
{
    const char *error;
    if (!cur()) return;
    if (!gamesToggle(cur(), &error)) { say(COL_BAD, "%s", error); return; }
    g_app.status[0] = '\0';
    gamesLoadStates();
    moduleReload();
}

static void setCity(int city)
{
    char msg[200] = "";
    bool ok = clockSet(city, msg, sizeof(msg));
    say(ok ? COL_OK : COL_BAD, "%s", msg);
    g_app.city = clockCity();
}

static void act(const Row *r)
{
    char when[40];
    Title *t;
    switch (r->act) {
    case A_TOGGLE: toggleGame(); break;
    case A_OPEN:
        for (u32 i = 0; i < g_count; i++) if (g_titles[i].id == r->tid) g_app.cursor = i;
        go(S_GAME);
        break;
    case A_KEEP:
        t = gamesFind(r->tid);
        if (t) t->keep = t->keep == KEEP_LOCAL ? KEEP_CLOUD : KEEP_LOCAL;
        break;
    case A_HISTORY:
        g_historyCount = 0;
        go(S_HISTORY);
        startJob(JOB_HISTORY, "Leyendo el historial...", 0);
        break;
    case A_CLOUD:
        askUser("Usar la de la nube", "Usar la nube", useCloud,
                "La partida de esta consola se reemplazará por la de %s. Antes se guarda una copia en la SD.",
                cur()->st.device[0] ? cur()->st.device : "la nube");
        break;
    case A_LOCAL:
        askUser("Usar la de esta consola", "Usar esta", useLocal,
                "La de esta consola pasará a ser la principal y reemplazará a la de las demás. La otra queda en el historial.");
        break;
    case A_UNDO:
        askUser("Deshacer", "Deshacer", useUndo, "Vuelve la partida que había en esta consola antes de la última descarga.");
        break;
    case A_VERSION:
        if (g_app.row == 0) { say(COL_DIM, "Esa es la partida actual."); break; }
        s_pick = g_history[g_app.row].version;
        whenText(g_history[g_app.row].time, when, sizeof(when));
        askUser("Volver a esta partida", "Volver", restorePicked,
                "Todas tus consolas pasarán a la partida de %s, %s. La de ahora queda en el historial.", g_history[g_app.row].device, when);
        break;
    case A_SERVER: go(S_SERVER); break;
    case A_KEEPSRV: s_pair.addr[0] = '\0'; askName(); break;
    case A_GITHUB: openGithub(false); break;
    case A_GHALL: openGithub(true); break;
    case A_GHPICK: pickRepo(&g_ghRepos[r->value]); break;
    case A_GHNEW:
    case A_GHGIVE: say(COL_DIM, "Se hace en el móvil o en el PC. Cuando acabes, baja a la siguiente opción."); break;
    case A_GHAGAIN: startJob(JOB_GHREPOS, "Mirando en GitHub...", 0); break;
    case A_SCAN: openScan(); break;
    case A_TYPE: typeServer(false); break;
    case A_CODE: typeServer(true); break;
    case A_NAMEOK: nameDone(); break;
    case A_NAMETYPE: typeText("Nombre de esta consola", g_app.name, g_app.name, sizeof(g_app.name)); break;
    case A_CONSOLE: openDesigns(); break;
    case A_TEST: startJob(JOB_TEST, "Probando la conexión...", 0); break;
    case A_AUTO: setAuto(); break;
    case A_CLOCK: go(S_CLOCK); break;
    case A_CLOCKSW: setCity(g_app.city >= 0 ? -1 : 0); break;
    case A_CITY: setCity(r->value); break;
    case A_CLOCKNOW:
        startJob(JOB_CLOCK, "Conectando...", 0); // primero la wifi; sigue en jobDone
        break;
    case A_MODULE: if (moduleAsk(false)) g_app.busy = "Arrancando el módulo..."; break;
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
        if (!when) say(COL_BAD, off == 1 ? "El módulo del reloj no ve la wifi." : "Hay wifi, pero ningún servidor de hora ha contestado.");
        else if (!ok) say(COL_BAD, "La consola no ha dejado cambiar la hora.");
        else if (off > -2 && off < 2) say(COL_OK, "Ya estaba en hora.");
        else say(COL_OK, "En hora. Iba %ld segundos %s.", off < 0 ? -off : off, off < 0 ? "adelantada" : "atrasada");
    } else if (!s_clockWait) say(COL_BAD, "El módulo del reloj no ha contestado.");
    if (!s_clockWait) g_app.busy = NULL;
}

// ---- Mandos ----

static bool inside(touchPosition t, int x, int y, int w, int h) { return t.px >= x && t.px < x + w && t.py >= y && t.py < y + h; }

static void inputAsk(u32 down, touchPosition tp)
{
    Ask *a = &g_app.ask;
    bool ok = (down & KEY_A) && a->yes, no = (down & KEY_B) || ((down & KEY_A) && !a->yes);
    if (down & (KEY_LEFT | KEY_RIGHT)) a->yes = (down & KEY_RIGHT) != 0;
    if (down & KEY_TOUCH) { ok = inside(tp, 164, 172, 124, 32); no = inside(tp, 32, 172, 124, 32); }
    if (!ok && !no) return;
    a->open = false;
    if (ok) a->run();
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
    if (down & KEY_SELECT) { go(g_app.screen == S_HOME ? S_NEWS : g_app.screen == S_NEWS ? S_SETTINGS : S_HOME); return true; }
    if ((down & KEY_Y) && g_app.screen != S_SETTINGS) { startSync(); return true; }
    return false;
}

// Mueve el cursor por una cuadricula. true si se ha pulsado sobre lo que ya estaba elegido.
static bool moveGrid(u32 rep, u32 down, touchPosition tp, u32 count, u32 *cursor, u32 *top)
{
    s32 i = (s32)*cursor;
    bool open = false;
    if (!count) return false;
    if (rep & KEY_LEFT) i--;
    if (rep & KEY_RIGHT) i++;
    if (rep & KEY_UP && i >= COLS) i -= COLS;
    if (rep & KEY_DOWN) i += COLS;
    if (rep & KEY_L) i -= COLS * GRID_VIS;
    if (rep & KEY_R) i += COLS * GRID_VIS;
    if (i < 0) i = 0;
    if (i >= (s32)count) i = (s32)count - 1;
    if ((down & KEY_TOUCH) && inside(tp, 5, 5, COLS * 61, GRID_VIS * 65)) {
        u32 hit = (*top + (tp.py - 5) / 65) * COLS + (tp.px - 5) / 61;
        if (hit < count) { open = hit == *cursor; i = (s32)hit; }
    }
    if (i != (s32)*cursor) g_app.status[0] = '\0';
    *cursor = i;
    if (*cursor / COLS < *top) *top = *cursor / COLS;
    if (*cursor / COLS >= *top + GRID_VIS) *top = *cursor / COLS - GRID_VIS + 1;
    return open;
}

static void inputHome(u32 down, u32 rep, touchPosition tp)
{
    if (inputNav(down, tp)) return;
    bool open = moveGrid(rep, down, tp, g_count, &g_app.cursor, &g_app.gridTop);
    if (!g_count) return;
    if (down & KEY_X) toggleGame();
    else if (open || (down & KEY_A)) go(S_GAME);
}

static bool button(u32 down, touchPosition tp) { return (down & KEY_START) || ((down & KEY_TOUCH) && tp.py >= NAV_Y); }

static void inputPick(u32 down, u32 rep, touchPosition tp)
{
    if (button(down, tp)) { endPick(); return; }
    if (down & KEY_B) { leaveSetup(); return; }
    moveGrid(rep, down, tp, g_count, &g_app.cursor, &g_app.gridTop);
    bool hit = (down & KEY_A) || ((down & KEY_TOUCH) && inside(tp, 5, 5, COLS * 61, GRID_VIS * 65));
    if (hit && cur()) {
        Title *t = cur();
        if (t->cloud.selected && t->pick) say(COL_DIM, "Ya se sincroniza en tu cuenta. Para quitarlo, hazlo luego desde la lista de juegos.");
        else t->pick = !t->pick;
    }
    if (down & KEY_X) { // todos los que tienen partida, o ninguno
        bool all = true;
        for (u32 i = 0; i < g_count; i++) if (g_titles[i].save == SAVE_YES || g_titles[i].cloud.version) all &= g_titles[i].pick;
        for (u32 i = 0; i < g_count; i++)
            if (g_titles[i].save == SAVE_YES || g_titles[i].cloud.version) g_titles[i].pick = !all || g_titles[i].cloud.selected;
    }
}

static void inputDesign(u32 down, u32 rep, touchPosition tp)
{
    if (down & KEY_Y) { typeText("Nombre de esta consola", g_app.name, g_app.name, sizeof(g_app.name)); return; }
    if (down & KEY_X) { g_app.allDesigns = !g_app.allDesigns; openDesigns(); return; }
    if (down & KEY_B) { if (g_app.setup) leaveSetup(); else go(S_SETTINGS); return; }
    bool open = moveGrid(rep, down, tp, g_app.designCount, &g_app.dcursor, &g_app.dtop);
    if (open || (down & KEY_A) || button(down, tp)) saveDesign();
}

static void inputRows(u32 down, u32 rep, touchPosition tp)
{
    static const Screen back[] = {S_HOME, S_HOME, S_GAME, S_HOME, S_HOME, S_SETTINGS, S_SETTINGS, S_SETTINGS, S_PICK, S_SETTINGS, S_SERVER, S_SERVER, S_SERVER, S_SERVER};
    Screen s = g_app.screen;
    u32 n = g_app.rowCount, vis = visibleRows();
    if ((s == S_SETTINGS || s == S_NEWS) && inputNav(down, tp)) return;
    if (s == S_MERGE && button(down, tp)) { finishSetup(); return; }
    if ((down & KEY_B) && s == S_SERVER && g_app.setup) { leaveSetup(); return; }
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
        // En el historial un toque suelto solo elige: volver atras no debe ser un descuido.
        if (s != S_HISTORY || i == g_app.row) down |= KEY_A;
        g_app.row = i;
    }
    if (s == S_HISTORY && (down & KEY_X)) {
        const SaveVersion *v = &g_history[g_app.row];
        Job j = {.kind = JOB_PIN, .cfg = g_cfg, .tid = cur()->id, .version = v->version, .on = !v->pinned};
        runJob(&j, "Un momento...");
    } else if (down & KEY_A) {
        Row r = s_rows[g_app.row];
        act(&r);
    }
}

int main(void)
{
    static const char *const dirs[] = {"sdmc:/3ds", SD(SS_DIR), "sdmc:/luma", "sdmc:/luma/sysmodules", SD(SS_STATE_DIR),
                                       SD(SS_REQ_DIR), SD(SS_BACKUP_DIR), SD(SS_TMP_DIR), SD(SS_ICON_DIR)};
    romfsInit();
    bool ready = uiInit();
    cfguInit();
    amInit();
    CFGU_GetSystemModel(&g_app.model);
    if (g_app.model > 5) g_app.model = 0;
    for (u32 i = 0; i < sizeof(dirs) / sizeof(*dirs); i++) mkdir(dirs[i], 0777);

    bool listOk = gamesLoadSelection();
    configLoad();
    if (ready) gamesLoad(drawLoading);
    if (g_paired) gamesLoadCloudFile();
    gamesLoadStates();
    bool updated = moduleUpdate();
    moduleRefresh();
    g_app.city = clockCity();
    if (updated) say(COL_WARN, "Módulo actualizado. Reinicia la consola para usarlo.");
    if (!listOk) say(COL_BAD, "No se pudo leer la lista de juegos: revisa la SD.");
    hidSetRepeatParameters(20, 5);
    if (!g_paired || access(SD(SS_SEEN_FILE), F_OK) != 0) { // sin empezar o a medias
        g_app.setup = true;
        g_app.screen = S_SERVER; // sin go(): lo que haya que decir se queda
    }
    else refreshAccount(NULL);

    while (ready && aptMainLoop()) {
        Job j;
        touchPosition tp = {0};
        hidScanInput();
        u32 down = hidKeysDown(), rep = hidKeysDownRepeat();
        if (down & KEY_TOUCH) hidTouchRead(&tp);
        pollSync();
        pollClock();
        pollScan();
        if (jobFinished(&j)) {
            Job next = s_queued;
            s_queued.kind = JOB_NONE;
            jobDone(&j);
            if (next.kind != JOB_NONE) { runJob(&next, s_queuedText); }
        }
        buildRows();
        if (g_app.syncing && g_app.syncSecs >= SYNC_LONG && (down & KEY_B)) leaveSync();
        else if (!g_app.syncing && !g_app.busy) {
            Screen s = g_app.screen;
            if (g_app.ask.open) inputAsk(down, tp);
            else if (s == S_GHCODE) { if (down & (KEY_B | KEY_TOUCH)) { jobCancel(); go(S_SERVER); } }
            else if (s == S_SCAN) { if (down & (KEY_B | KEY_TOUCH)) closeScan(); }
            else if (s == S_PICK) inputPick(down, rep, tp);
            else if (s == S_DESIGN) inputDesign(down, rep, tp);
            else if ((down & KEY_START) && s != S_MERGE) break;
            else if (s == S_HOME) inputHome(down, rep, tp);
            else inputRows(down, rep, tp);
            buildRows();
        }
        draw();
    }

    scanStop();
    jobCancel();
    jobWait();
    netRelease();
    // Si se cierra a la fuerza en plena escritura, esperar a que el modulo acabe.
    for (int i = 0; g_app.syncing && i < 600; i++) { pollSync(); svcSleepThread(100 * 1000 * 1000LL); }
    gamesFree();
    amExit();
    cfguExit();
    uiExit();
    romfsExit();
    return 0;
}
