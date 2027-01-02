#include "app.h"
#include "folder.h"
#include "ghapp.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static const char *const s_models[] = {"3DS", "3DS XL", "New 3DS", "2DS", "New 3DS XL", "New 2DS XL"};

int rowsY(void)
{
    Screen s = g_app.screen;
    return s == S_SETTINGS || s == S_NEWS ? 4 : 32;
}

void whenText(u32 t, char *out, size_t cap)
{
    static const char *const mon[] = {N("ene"), N("feb"), N("mar"), N("abr"), N("may"), N("jun"), N("jul"), N("ago"), N("sep"), N("oct"), N("nov"), N("dic")};
    char day[24];
    bool ja = strcmp(g_langs[langNow()].code, "ja") == 0;
    if (!t) { snprintf(out, cap, T("fecha desconocida")); return; }
    time_t v = t; // already in local time
    struct tm d = *gmtime(&v);
    if (ja) snprintf(day, sizeof(day), "%d月%d日", d.tm_mon + 1, d.tm_mday); // the other way round
    else snprintf(day, sizeof(day), "%d %s", d.tm_mday, T(mon[d.tm_mon]));
    s32 days = (s32)(localNow() / 86400) - (s32)(t / 86400);
    if (days == 0) snprintf(out, cap, T("hoy a las %02d:%02d"), d.tm_hour, d.tm_min);
    else if (days == 1) snprintf(out, cap, T("ayer a las %02d:%02d"), d.tm_hour, d.tm_min);
    else if (days > 1 && days < 100) snprintf(out, cap, T("hace %ld días, %s"), days, day);
    else if (ja) snprintf(out, cap, "%d年%s", d.tm_year + 1900, day);
    else snprintf(out, cap, "%s %d", day, d.tm_year + 1900);
}

// ---- Top screen ----

static bool stateLook(const Title *t, Icon *icon, u32 *color, char *out, size_t cap)
{
    const char *dev = t->st.device[0] ? t->st.device : T("esta consola");
    *icon = I_CLOUD;
    *color = COL_DIM;
    if (!gamesChosen(t)) { snprintf(out, cap, T("No se sincroniza.")); return false; }
    if (!t->installed) { snprintf(out, cap, onlyOne() ? T("Su partida está en la nube.") : T("Se sincroniza en tus otros equipos.")); return true; }
    *color = COL_MAIN;
    switch (t->st.status) {
    case ST_OK: *icon = I_CHECK; *color = COL_OK; snprintf(out, cap, T("Al día. Última partida: %s."), dev); break;
    case ST_UPLOAD: *icon = I_UP; snprintf(out, cap, T("Pendiente de subir.")); break;
    case ST_DOWNLOAD: *icon = I_DOWN; snprintf(out, cap, T("Hay una partida más nueva, de %s."), dev); break;
    case ST_FRESH:
    case ST_CONFLICT: *icon = I_WARN; *color = COL_WARN; snprintf(out, cap, T("Dos partidas distintas: elige una.")); break;
    case ST_NOSAVE: *icon = I_DOWN; *color = COL_WARN; snprintf(out, cap, T("Sin descargar: abre el juego una vez.")); break;
    case ST_ERROR: *icon = I_WARN; *color = COL_BAD; snprintf(out, cap, T("Error. Revisa /3ds/SaveSync/log.txt.")); break;
    default: snprintf(out, cap, t->save == SAVE_NO ? T("Marcado. Todavía no tiene partida.") : T("Marcado. Aún sin sincronizar."));
    }
    return true;
}

static u32 themeOf(Screen s)
{
    switch (s) {
    case S_NEWS: return COL_RUST;
    case S_PICK: case S_MERGE: case S_ALL: case S_DESIGN: case S_WHO: return COL_LEAF;
    case S_SETTINGS: case S_CLOCK: case S_LANG: case S_LIGHT: case S_DEVICES: case S_SERVER: case S_SCAN: case S_GHCODE: case S_GHREPO: return COL_GRAPE;
    default: return COL_MAIN;
    }
}

static float s_enter = 9; // seconds since the app finished opening
static float s_slide; // a new screen slides into place: 1 from the right, -1 from the left
static void header(void)
{
    char s[160];
    uiSky();
    uiGrad(0, 0, 400, 31, RGB(0x2196E3), COL_MAIN);
    uiRect(0, 31, 400, 3, g_app.screen == S_HOME || g_app.screen == S_GAME || g_app.screen == S_HISTORY ? RGB(0x8CC83C) : themeOf(g_app.screen));
    uiIcon(I_CLOUD, 10, 3, 24, COL_WHITE);
    uiLogo(42, 4);
    if (g_app.setup) { // server, console, games
        static const u8 steps[] = {[S_SERVER] = 1, [S_SCAN] = 1, [S_GHCODE] = 1, [S_GHREPO] = 1, [S_WHO] = 2, [S_DESIGN] = 2, [S_ALL] = 3, [S_PICK] = 3, [S_MERGE] = 3};
        u32 k = g_app.screen < sizeof(steps) ? steps[g_app.screen] : 0;
        snprintf(s, sizeof(s), k ? T("Paso %lu de 3") : T("Primera configuración"), k);
    }
    else if (!g_paired) snprintf(s, sizeof(s), T("Sin servidor"));
    else if (g_app.offline) snprintf(s, sizeof(s), g_app.offline == 2 ? T("Sin permiso") : T("Sin conexión"));
    else ssFormatAddress(&g_cfg, s, sizeof(s));
    bool spin = jobRunning() && !g_app.busy;
    if (spin) uiSpinner(380, 15, 16, COL_WHITE);
    uiText(spin ? 366 : 390, 7, 0.48f, COL_WHITE, RIGHT, 220, s);
}

// The consoles that do have it, up to the edge of the card; if they don't all fit, how many are left.
static void owners(const Title *t, float x, float y)
{
    u32 total = 0, done = 0, fit = (u32)((376 - x) / 25);
    char s[12];
    for (u32 i = 0; i < g_deviceCount; i++) total += (t->cloud.where & BIT(i)) && (int)i != g_me;
    if (total > fit && fit) fit--; // room for the number
    for (u32 i = 0; i < g_deviceCount && done < fit; i++) {
        if (!(t->cloud.where & BIT(i)) || (int)i == g_me) continue;
        uiConsole(g_devices[i].design, x + 25 * done++, y, 24);
    }
    if (done == total) return;
    snprintf(s, sizeof(s), "+%lu", total - done);
    uiText(x + 25 * done + 2, y + 4, 0.45f, COL_DIM, LEFT, 0, s);
}

static void cardGame(const Title *t)
{
    char s[256], w[80];
    Icon icon;
    u32 color;
    uiCard(12, 44, 376, 104, 10);
    uiRound(24, 54, 72, 72, 10, COL_SOFT);
    gamesDrawIcon(t, 36, 66, 48, false);
    bool official = ssIsOfficial(t->id);
    uiText(60, 129, 0.42f, COL_DIM, CENTER, 88, official ? T("Oficial") : T("No oficial"));
    uiWrap(108, 52, 0.6f, COL_INK, 268, t->name);
    stateLook(t, &icon, &color, s, sizeof(s));
    if (g_app.screen == S_PICK) {
        color = t->pick ? COL_OK : COL_DIM;
        icon = t->pick ? I_CHECK : I_CLOUD;
        snprintf(s, sizeof(s), t->pick ? T("Se va a sincronizar") : T("No se sincroniza"));
    }
    uiRound(108, 120, 20, 20, 10, color);
    uiIcon(icon, 112, 124, 12, COL_WHITE);
    uiText(134, 122, 0.47f, color, LEFT, 244, s);
    if (!official && t->installed && t->save == SAVE_NO && !ssFolder(t->id)) { // many ports and emulators do this
        uiWrap(108, 88, 0.43f, COL_DIM, 270, T("Sin partida en la consola. Si la guarda en una carpeta de la SD, Resume no puede verla."));
        return;
    }
    if (g_app.screen != S_PICK && t->installed) return;
    // Where it comes from: the local save and the cloud one, or who has the game.
    float y = t->installed ? 104 : 106;
    if (!t->installed) snprintf(s, sizeof(s), "%s", T("No instalado"));
    else if (t->save == SAVE_NO) snprintf(s, sizeof(s), T("Aquí todavía no tiene partida"));
    else { whenText(t->saved, w, sizeof(w)); snprintf(s, sizeof(s), T("Aquí: %s"), w); }
    float after = 108 + uiText(108, 90, 0.43f, COL_DIM, LEFT, 270, s);
    if (!t->installed) owners(t, after + 8, 84);
    if (t->cloud.version) {
        whenText(t->cloud.saved ? t->cloud.saved : t->cloud.created, w, sizeof(w));
        snprintf(s, sizeof(s), "%s: %s", t->cloud.device, w);
        uiText(108, y, 0.43f, COL_DIM, LEFT, 270, s);
    }
}

static void side(float x, bool on, bool best, int design, const char *who, const char *when)
{
    uiRound(x, 62, 184, 92, 10, on ? COL_MAIN : COL_LINE);
    uiRound(x + 2, 64, 180, 88, 8, COL_CARD);
    uiConsole(design, x + 10, 74, 48);
    uiText(x + 66, 76, 0.52f, COL_INK, LEFT, 110, who);
    uiWrap(x + 66, 94, 0.44f, COL_DIM, 112, when);
    if (best) {
        uiRound(x + 10, 130, 92, 18, 9, COL_OK);
        uiText(x + 56, 132, 0.42f, COL_WHITE, CENTER, 84, T("Recomendada"));
    }
    if (on) { uiRound(x + 156, 126, 22, 22, 11, COL_MAIN); uiIcon(I_CHECK, x + 159, 129, 16, COL_WHITE); }
}

// Both saves, side by side.
static void cardChoice(const Title *t, u8 keep)
{
    char a[64], b[64], s[400];
    u8 best = gamesNewest(t);
    bool fresh = g_app.recovering && best == KEEP_LOCAL && !t->st.base;
    if (fresh) best = KEEP_CLOUD;
    whenText(t->saved, a, sizeof(a));
    whenText(t->cloud.saved, b, sizeof(b));
    uiText(200, 40, 0.55f, COL_INK, CENTER, 376, t->name);
    side(12, keep == KEEP_LOCAL, best == KEEP_LOCAL, g_me >= 0 ? g_devices[g_me].design : -1, T("Esta consola"), a);
    side(204, keep == KEEP_CLOUD, best == KEEP_CLOUD, t->cloud.design, t->cloud.device[0] ? t->cloud.device : T("La nube"), b);
    if (keep == KEEP_LOCAL) snprintf(s, sizeof(s), T("Se sube la de esta consola y reemplaza a la de la nube. La otra queda en el historial."));
    else if (keep == KEEP_CLOUD) snprintf(s, sizeof(s), T("Se reemplaza la partida de ESTA consola. Antes se guarda una copia en la SD."));
    else snprintf(s, sizeof(s), T("Elige qué partida quieres conservar."));
    if (fresh) snprintf(s, sizeof(s), T("La de aquí es más nueva, pero quizá sea de haber empezado de cero en esta SD. La que no elijas no se pierde."));
    if (best == KEEP_NONE && keep) strcat(s, T(" No se sabe cuál es más nueva."));
    if (!g_app.status[0]) uiWrap(16, 162, 0.48f, keep == KEEP_CLOUD ? COL_WARN : COL_DIM, 370, s);
}

static void cardDesign(void)
{
    char s[128];
    const Design *d = &g_designs[g_app.designs[g_app.dcursor]];
    uiCard(12, 42, 376, 122, 10);
    uiConsoleBig(g_app.designs[g_app.dcursor], 84, 50);
    if (g_app.status[0]) return;
    snprintf(s, sizeof(s), "%s · %s", s_models[d->model], T(d->name));
    uiText(20, 170, 0.5f, COL_INK, LEFT, 200, s);
    uiText(380, 170, 0.5f, COL_MAIN, RIGHT, 165, g_app.name);
    uiText(20, 190, 0.45f, COL_DIM, LEFT, 370, g_app.setup ? T("¿Cuál es esta consola? Con \uE003 puedes cambiarle el nombre.") : T("Imagen y nombre de esta consola"));
}

static void cardClock(void)
{
    char s[160], w[64];
    u32 now = localNow(), when;
    s32 off;
    bool ok;
    uiCard(12, 44, 376, 104, 10);
    uiRound(32, 68, 56, 56, 28, COL_GRAPE);
    uiIcon(I_CLOCK, 42, 78, 36, COL_WHITE);
    snprintf(s, sizeof(s), "%02lu:%02lu:%02lu", now / 3600 % 24, now / 60 % 60, now % 60);
    uiText(106, 54, 1.05f, COL_INK, LEFT, 0, s);
    time_t v = now;
    struct tm d = *gmtime(&v);
    snprintf(s, sizeof(s), "%d/%d/%d", d.tm_mday, d.tm_mon + 1, d.tm_year + 1900);
    uiText(106, 92, 0.5f, COL_DIM, LEFT, 0, s);
    if (clockLast(&when, &off, &ok) && when) {
        whenText(when, w, sizeof(w));
        snprintf(s, sizeof(s), ok ? T("Último ajuste de la hora: %s") : T("Falló: %s"), w);
        uiText(106, 116, 0.45f, ok ? COL_DIM : COL_BAD, LEFT, 270, s);
    }
}

static void cardText(const char *title, const char *text)
{
    uiCard(12, 44, 376, 104, 10);
    uiText(28, 54, 0.65f, themeOf(g_app.screen), LEFT, 344, title);
    uiWrap(28, 78, 0.5f, COL_DIM, 344, text);
}

static void cardWho(const Row *r)
{
    char s[400], t[128];
    if (g_app.match >= 0 && g_app.match < (int)g_deviceCount) {
        const Device *d = &g_devices[g_app.match];
        u32 n = gamesOf(g_app.match);
        snprintf(t, sizeof(t), T("¿Eres tú, %s?"), d->name);
        snprintf(s, sizeof(s), n == 1 ? T("Esta consola ya estaba en tu cuenta, con %lu partida guardada.") : T("Esta consola ya estaba en tu cuenta, con %lu partidas guardadas."), n);
        if (d->design < 0) { cardText(t, s); return; }
        uiCard(12, 42, 376, 122, 10);
        uiConsoleBig(d->design, 84, 50);
        if (g_app.status[0]) return;
        uiText(200, 168, 0.65f, COL_INK, CENTER, 370, t);
        uiText(200, 191, 0.46f, COL_DIM, CENTER, 380, s);
        return;
    }
    if (!r || r->act != A_WHO) {
        cardText(T("¿Ya tenías esta consola?"), T("En tu cuenta ya hay partidas. Si has cambiado o formateado la SD, o si esta consola sustituye a otra, indica cuál era y lo recuperarás todo."));
        return;
    }
    snprintf(t, sizeof(t), T("¿Es %s?"), r->title);
    cardText(t, T("Esta consola conservará su nombre, su imagen y sus partidas. Elígela solo si es la misma o si la sustituye."));
}

static void cardServer(void)
{
    static const char *const how[] = {N("En el PC, abre la web de tu servidor"), N("Pulsa \"Emparejar una consola\""), N("Escanea aquí el código QR que aparece")};
    int act = g_app.rowCount ? (int)g_rowsView[g_app.row].act : -1;
    if (act == A_GHALL) {
        cardText(T("GitHub automático"), T("Escribes un código en el teléfono y la app crea un repositorio privado. A cambio, el permiso incluye todos tus repositorios y se guarda en la SD."));
        return;
    }
    if (GH_ANY && act != A_SCAN && act != A_TYPE) {
        cardText(g_app.setup ? T("¿Dónde guardas las partidas?") : T("Servidor"),
                 T("En un repositorio privado de tu cuenta de GitHub: es gratis y funciona en cualquier sitio. O en un servidor tuyo, si tienes uno."));
        return;
    }
    uiCard(12, 42, 376, 112, 10);
    uiText(28, 50, 0.65f, COL_INK, LEFT, 344, g_app.setup ? T("¿Cuál es tu servidor?") : T("Servidor"));
    for (int i = 0; i < 3; i++) {
        float y = 76 + i * 24;
        char n[2] = {(char)('1' + i), 0};
        uiRound(28, y, 20, 20, 10, COL_SOFT);
        uiText(38, y + 3, 0.47f, COL_MAIN, CENTER, 0, n);
        uiText(56, y + 2, 0.5f, COL_DIM, LEFT, 316, T(how[i]));
    }
}

static void drawQr(const GhQr *q, float x, float y, float side)
{
    int cell = (int)side / (q->size + 6);
    float w = cell * (q->size + 6);
    uiRect(x, y, w, w, COL_WHITE);
    for (int j = 0; j < q->size; j++)
        for (int i = 0, n; i < q->size; i += n) {
            const char *p = q->bits + j * q->size + i;
            for (n = 1; i + n < q->size && p[n] == *p; n++);
            if (*p == '#') uiRect(x + (i + 3) * cell, y + (j + 3) * cell, n * cell, cell, COL_INK);
        }
}

static void cardQr(const GhQr *q, const char *title, const char *text, const char *link)
{
    uiCard(12, 40, 376, 168, 10);
    drawQr(q, 18, 46, 156);
    uiWrap(184, 50, 0.6f, COL_INK, 194, title);
    uiWrap(184, 92, 0.47f, COL_DIM, 194, text);
    uiText(184, 188, 0.42f, COL_MAIN, LEFT, 198, link);
}

static void cardRepo(const Row *r)
{
    if (r && r->act == A_GHNEW)
        cardQr(&ghQrNew, T("Crea un repositorio"), T("Ábrelo con el teléfono. Ya viene privado y con nombre: ve hasta el final y pulsa \"Create repository\"."), "github.com/new");
    else if (r && r->act == A_GHGIVE)
        cardQr(&ghQrGive, T("Dale permiso"), T("Elige \"Only select repositories\", marca el repositorio que has creado y pulsa \"Install\". Resume no podrá ver los demás."),
               "github.com/apps/" GH_SLUG);
    else if (g_ghRepoCount) cardText(T("Elige el repositorio"), T("Ahí se guardarán las partidas de todas tus consolas. Usa el mismo en todas."));
    else cardText(T("Ya casi está"), T("Cuando tengas el repositorio y le hayas dado permiso, pulsa \uE000 para seguir."));
}

// The camera, with corner marks to show where to place the code.
static void drawScan(void)
{
    scanDraw();
    for (int i = 0; i < 4; i++) {
        float x = i & 1 ? 296 : 104, y = i & 2 ? 216 : 24;
        uiRect(i & 1 ? x - 28 : x, i & 2 ? y - 5 : y, 28, 5, COL_WHITE);
        uiRect(i & 1 ? x - 5 : x, i & 2 ? y - 28 : y, 5, 28, COL_WHITE);
    }
}

static void cardNews(void)
{
    char s[256], w[64];
    whenText(g_newsSince, w, sizeof(w));
    if (!g_newsSince) snprintf(s, sizeof(s), T("Aquí verás lo que cambie en tus equipos desde la última vez que abriste la app."));
    else snprintf(s, sizeof(s), g_newsCount ? T("Lo que ha pasado desde la última vez (%s).") : T("Nada nuevo desde la última vez (%s)."), w);
    uiCard(12, 44, 376, 76, 10);
    uiText(28, 52, 0.65f, COL_RUST, LEFT, 344, T("Novedades"));
    uiWrap(28, 76, 0.5f, COL_DIM, 344, s);
}

static void fact(float y, Icon icon, u32 color, const char *text)
{
    uiRound(20, y, 20, 20, 10, color);
    uiIcon(icon, 24, y + 4, 12, COL_WHITE);
    uiText(48, y + 2, 0.5f, COL_INK, LEFT, 262, text);
}

static void pill(float x, float y, float w, float h, float r, u32 color)
{
    if (r < 1.5f) uiRect(x, y, w, h, color); else uiRound(x, y, w, h, r, color);
}

// A section for each game, in the order they are synced, filled from left to right. The one under way is wider.
static void passBar(float x, float y, float w, float h)
{
    u32 n = g_app.pass.total;
    if (!n) return;
    u32 at = (u32)g_app.pass.shown;
    float gap = n > 90 ? 0 : n > 45 ? 1 : 2, each = (w - gap * (n - 1)) / n;
    static float extra; // of the one under way
    if (!g_app.pass.shown) extra = 0;
    uiEase(&extra, at < n && each < 44 && n > 1 ? 44 - each : 0, 10);
    each -= n > 1 ? extra / (n - 1) : 0;
    for (u32 i = 0; i < n; i++) {
        const Title *t = &g_titles[g_app.pass.order[i]];
        bool now = i == at;
        // As it moves on, the wide one narrows and the next one widens: at the same pace, so the total doesn't change.
        float k = now && n > 1 ? each + extra * (n / (float)(n - 1)) : each;
        u32 color = t->st.status == ST_ERROR ? COL_BAD : ssIsConflict(t->st.status) ? COL_WARN : t->st.status == ST_UPLOAD || t->st.status == ST_DOWNLOAD ? COL_DIM : COL_LEAF;
        float r = k < 12 ? k / 2 : 6;
        float part = g_app.pass.shown - i;
        pill(x, y, k, h, r, now ? uiMix(COL_SOFT, COL_MAIN, 0.15f + 0.1f * uiWave(1.2f)) : i < at ? color : COL_LINE);
        if (now && part > 0.01f) pill(x, y, 2 * r + (k - 2 * r) * part, h, r, i < g_app.pass.done ? color : g_app.pass.doing == DOING_DOWN ? COL_LEAF : COL_MAIN);
        x += k + gap;
    }
}

static void cardPass(void)
{
    char s[160];
    const Title *t = g_app.pass.tid ? gamesFind(0x0004000000000000ULL | g_app.pass.tid) : NULL;
    u32 moved = g_app.pass.moved, size = g_app.pass.size, speed = g_app.pass.speed;
    bool moving = t && size, up = g_app.pass.doing == DOING_UP;
    uiCard(12, 44, 376, 126, 10);
    uiRound(24, 54, 72, 72, 10, COL_SOFT);
    static u32 last;
    static float in; // each game comes in from the right
    if (last != g_app.pass.tid) { last = g_app.pass.tid; in = 1; }
    uiEase(&in, 0, 12);
    if (t) gamesDrawIcon(t, 36 + 5 * in, 66 + 5 * in, 48 - 10 * in, false);
    else if (g_app.pass.ending) { // the circle grows, and then the stroke is drawn
        static float disc, mark;
        if (!g_app.pass.ended) { g_app.pass.ended = true; disc = mark = 0; }
        uiEase(&disc, 1, 16);
        if (disc > 0.8f) uiEase(&mark, 1, 9);
        uiIcon(I_DOT, 60 - 25 * disc, 90 - 25 * disc, 50 * disc, COL_LEAF);
        uiReveal(I_DONE, 35, 65, mark, COL_WHITE);
    }
    else uiSpinner(60, 90, 32, COL_MAIN);
    uiShift(14 * in, 0);
    uiText(108, 54, 0.62f, COL_INK, LEFT, 268, t ? t->name : g_app.pass.ending ? T("Terminando...") : T("Buscando cambios..."));
    uiShift(0, 0);
    if (t) {
        u32 color = !moving ? COL_DIM : up ? COL_MAIN : COL_LEAF;
        uiRound(108, 79, 20, 20, 10, color);
        uiIcon(!moving ? I_SYNC : up ? I_UP : I_DOWN, 112, 83, 12, COL_WHITE);
        uiText(134, 81, 0.5f, color, LEFT, 130, !moving ? T("Comprobando...") : moved == size ? T("Terminando...") : up ? T("Subiendo") : T("Descargando"));
    }
    if (moving) {
        snprintf(s, sizeof(s), T("%lu de %lu KB"), moved / 1024, (size + 1023) / 1024);
        uiText(108, 106, 0.5f, COL_DIM, LEFT, 150, s);
    }
    if (moving && speed) {
        snprintf(s, sizeof(s), "%lu KB/s", (speed + 512) / 1024);
        uiText(376, 79, 0.62f, COL_INK, RIGHT, 110, s);
        u32 left = (size - moved) / speed;
        if (left >= 60) snprintf(s, sizeof(s), T("quedan %lu min"), (left + 30) / 60); else snprintf(s, sizeof(s), T("quedan %lu s"), left);
        if (moved < size) uiText(376, 106, 0.5f, COL_DIM, RIGHT, 120, s);
    }
    passBar(24, 140, 352, 16);
    if (g_app.pass.ending) return;
    if (g_app.pass.stuck) { uiIcon(I_WARN, 20, 184, 20, COL_WARN); uiWrap(48, 184, 0.5f, COL_WARN, 330, T("Lleva un rato sin avanzar. Comprueba la red wifi.")); }
    else if (g_app.pass.first) { uiIcon(I_CLOUD, 20, 184, 20, COL_MAIN); uiWrap(48, 180, 0.5f, COL_DIM, 330, T("La primera vez tarda más, porque se sube todo. Deja la consola cargando.")); }
    else { uiIcon(I_CLOUD, 20, 184, 20, COL_MAIN); uiWrap(48, 184, 0.5f, COL_DIM, 330, T("Puedes cancelar cuando quieras: no se pierde nada.")); }
}

// How bright the light is at each moment, between 0 and 1, like the real one: see showLight.
static float lightNow(int mode)
{
    static Light was;
    static float at;
    static u64 last;
    u64 now = osGetTime();
    if (now - last > 200 || g_app.lightSeen.color != was.color || g_app.lightSeen.mode != was.mode) at = -0.25f;
    else at += (now - last) / 1000.0f;
    last = now;
    was = g_app.lightSeen;
    if (at < 0) return 0;
    if (mode == LIGHT_BREATH) { float k = sinf(3.1416f * at / 4.1f); return k * k; }
    float t = fmodf(at, 3.1f);
    return mode == LIGHT_BLINK && (t < 0.19f || (t > 0.47f && t < 0.66f));
}

// This console, with its light behind: to see whether they go together.
static void cardLight(void)
{
    Light l = g_app.lightSeen;
    u32 ink = lightInk(l.color);
    float k = lightNow(l.mode);
    uiCard(12, 42, 376, 122, 10);
    uiRound(12, 42, 376, 122, 10, uiMix(COL_CARD, ink, k * 0.6f));
    if (myDesign() >= 0) uiConsoleBig(myDesign(), 84, 50);
    else { uiRound(140, 92, 120, 22, 11, COL_SHADE); uiRound(142, 94, 116, 18, 9, uiMix(COL_LINE, ink, k)); }
    if (!g_app.status[0]) uiWrap(20, 171, 0.45f, COL_DIM, 284, T("Se enciende mientras se sube o se descarga una partida, para que no apagues la consola."));
}

static void drawTop(void)
{
    static const char *const hints[] = {
        N("\uE000 Abrir   \uE002 Marcar   \uE003 Sincronizar   SELECT Más"),
        N("\uE000 Elegir   \uE001 Volver   \uE003 Sincronizar"),
        N("\uE000 Volver a esta   \uE002 Fijar o quitar   \uE001 Atrás"),
        N("\uE000 Elegir   \uE001 Volver"),
        N("\uE000 Abrir   \uE001 Volver   \uE003 Sincronizar"),
        N("\uE000 Es esta   \uE003 Nombre   \uE002 Más modelos   \uE001 Cancelar"),
        N("\uE000 Elegir   \uE001 Volver"),
        N("\uE000 Marcar   \uE002 Todos   \uE001 Cancelar   START Continuar"),
        N("\uE000 Cambiar   \uE001 Atrás   START Empezar"),
        N("\uE000 Elegir   \uE001 Volver"),
        N("\uE000 Elegir   \uE001 Cancelar"),
        "",
        N("\uE001 Cancelar"),
        N("\uE000 Elegir   \uE001 Atrás"),
        N("\uE000 Elegir   \uE001 Atrás"),
        N("\uE000 Elegir   \uE001 Volver"),
        N("\uE000 Elegir   \uE001 Volver"),
        N("\uE000 Elegir   \uE001 Volver"),
    };
    PER_SCREEN(hints);
    const Title *t = cur();
    Screen s = g_app.screen;
    const Row *r = g_app.rowCount ? &g_rowsView[g_app.row] : NULL;
    if (s == S_SCAN) { drawScan(); return; }
    header();
    if (g_app.boot.on) {
        float w = 240 * g_app.boot.shown;
        uiBuddy(164, 62, false);
        uiText(200, 120, 0.6f, COL_INK, CENTER, 0, T("Leyendo tus juegos..."));
        uiRound(80, 150, 240, 8, 4, COL_CARD);
        uiRound(80, 150, w < 8 ? 8 : w, 8, 4, COL_LEAF);
        return;
    }
    if (g_app.syncing && g_app.pass.known) { cardPass(); return; }
    uiShift(24 * s_slide, 0);
    if (s == S_SETTINGS) {
        cardText(T("Ajustes"), g_paired && g_cfg.repo[0] ? T("Las partidas se guardan en tu repositorio privado de GitHub. En la web puedes ver cada cambio.") :
                 g_paired ? T("Puedes cambiar la dirección del servidor sin volver a emparejar: por ejemplo, de la de casa a la del túnel.") :
                 T("Empieza por el servidor. Lo demás se hace solo."));
    }
    else if (s == S_SERVER) cardServer();
    else if (s == S_GHCODE)
        cardQr(&ghQrLogin, T("Entra en GitHub"), T("Escanea esto con el teléfono, o abre la dirección de abajo, y escribe el código que aparece en la otra pantalla."),
               "github.com/login/device");
    else if (s == S_GHREPO) cardRepo(r);
    else if (s == S_WHO) cardWho(r);
    else if (s == S_ALL) {
        char text[500];
        u32 n = gamesOfficialHere();
        snprintf(text, sizeof(text), T("Aquí tienes %lu. Después puedes quitar los que no quieras. El homebrew no se incluye: muchos guardan en la SD y Resume no puede verlos, pero puedes marcarlos a mano."), n);
        cardText(T("¿Todos tus juegos oficiales?"), text);
    }
    else if (s == S_DESIGN) cardDesign();
    else if (s == S_CLOCK) cardClock();
    else if (s == S_LANG) cardText(T("Idioma"), T("También para los avisos del menú HOME. Si ves algo que mejorar, se corrige en GitHub."));
    else if (s == S_LIGHT) cardLight();
    else if (s == S_DEVICES) cardText(T("Tus equipos"), T("Las consolas y los PC que usan tu cuenta. Elige uno para cerrar su sesión y quitarlo de la lista. No se borra ninguna partida."));
    else if (s == S_NEWS) cardNews();
    else if (s == S_MERGE && r && r->game) { cardChoice(r->game, r->game->keep); }
    else if (s == S_GAME && t && gamesChosen(t) && ssIsConflict(t->st.status)) {
        cardChoice(t, r && r->act == A_CLOUD ? KEEP_CLOUD : r && r->act == A_LOCAL ? KEEP_LOCAL : KEEP_NONE);
    } else if (t) cardGame(t);
    else { uiCard(12, 44, 376, 104, 10); uiText(200, 84, 0.6f, COL_INK, CENTER, 350, g_count ? T("No hay nada en esta sección") : T("No hay juegos instalados en la SD")); }

    if (s == S_GHCODE || (s == S_GHREPO && r && (r->act == A_GHNEW || r->act == A_GHGIVE))) {
        // the QR takes the place of the messages
    } else if (g_app.status[0]) {
        uiCard(12, 154, 376, 54, 10);
        uiRound(18, 160, 6, 42, 3, g_app.statusColor);
        int lines = uiLines(0.48f, 274, g_app.status);
        bool room = lines <= 3; // for the cloud
        if (!room) lines = uiLines(0.48f, 348, g_app.status);
        uiWrap(32, 180 - 7.2f * (lines > 3 ? 3 : lines), 0.48f, g_app.statusColor, room ? 274 : 348, g_app.status);
        if (room) uiBuddy(312, 156, g_app.statusColor == COL_BAD || g_app.statusColor == COL_WARN);
    } else if (s == S_HISTORY)
        uiWrap(20, 156, 0.48f, COL_DIM, 360, T("Se guardan las últimas 30 partidas. Las que fijes con una estrella no se borran nunca."));
    else if (s == S_PICK)
        uiWrap(20, 156, 0.48f, COL_DIM, 360, g_app.recovering ? T("Estos son los que guardabas. Al continuar se descargan sus partidas; las de juegos sin instalar, cuando los instales.") :
               onlyOne() ? T("¿Qué juegos quieres guardar en la nube? Con \uE002 se marcan todos los de la sección que tienen partida.") :
               T("¿Qué juegos quieres sincronizar? Aparecen los de esta consola y los de tus otros equipos."));
    else if (s == S_CLOCK)
        uiWrap(20, 156, 0.48f, COL_DIM, 360, g_app.city >= 0 ? T("Al encender la consola, la hora se ajusta por internet, con el cambio de verano. Nunca con un juego abierto.") :
               T("Pon la hora que quieras en Configuración de la consola: Resume no la cambiará. Las fechas de las partidas se corrigen solas."));
    else if (s == S_HOME && g_count) {
        char line[128];
        snprintf(line, sizeof(line), g_sel.count == 1 ? T("1 juego se sincroniza") : T("%lu juegos se sincronizan"), g_sel.count);
        fact(158, I_SYNC, COL_LEAF, line);
        fact(182, I_POWER, g_running ? COL_LEAF : COL_WARN, g_running ? T("El módulo está funcionando") : T("Módulo parado: arráncalo en Ajustes"));
        uiBuddy(312, 157, !g_running || g_app.offline);
    }
    else if (s == S_SETTINGS) {
        char line[64];
        snprintf(line, sizeof(line), T("Versión %s"), VERSION);
        fact(158, I_POWER, g_running ? COL_LEAF : COL_WARN, g_running ? T("El módulo está funcionando") : T("El módulo está parado"));
        fact(182, I_DOWN, g_newVersion[0] ? COL_WARN : COL_MAIN, g_newVersion[0] ? T("Hay una versión nueva") : line);
        uiBuddy(312, 157, !g_running);
    }
    else if (s == S_NEWS) {
        bool pc = false;
        for (u32 i = 0; i < g_deviceCount; i++) pc |= uiIsPc(g_devices[i].design);
        uiText(20, 130, 0.48f, COL_INK, LEFT, 280, pc ? T("Tus equipos") : g_deviceCount == 1 ? T("Tu consola") : g_deviceCount ? T("Tus consolas") : "");
        for (u32 i = 0; i < g_deviceCount && i < 5; i++) {
            uiConsole(g_devices[i].design, 20 + 58 * i, 150, 40);
            uiText(40 + 58 * i, 192, 0.4f, (int)i == g_me ? COL_RUST : COL_DIM, CENTER, 56, g_devices[i].name);
        }
        uiBuddy(312, 157, g_app.offline);
    }
    else if (s != S_DESIGN && s != S_WHO && s != S_MERGE && !(s == S_GAME && t && gamesChosen(t) && ssIsConflict(t->st.status))) uiBuddy(312, 157, false);
    uiShift(0, 0);
    uiRect(0, 214, 400, 26, COL_CARD);
    uiRect(0, 214, 400, 1, COL_SHADE);
    bool tabs = uiNew3DS() && !g_app.ask.open && (s == S_HOME || s == S_NEWS || s == S_SETTINGS); // they change tabs
    for (int i = 0; tabs && i < 2; i++) {
        uiKey(i ? I_ZR : I_ZL, i ? 373 : 8, 220, COL_DIM);
    }
    uiText(200, 219, 0.45f, COL_DIM, CENTER, tabs ? 340 : 390, g_app.ask.open ? g_app.ask.run ? T("\uE000 Elegir   \uE001 Cancelar") : T("\uE000 Entendido") : T(hints[s]));
}

// ---- Bottom screen ----

static void nav(void)
{
    static const struct { Icon icon; const char *text; Screen s; } tabs[] = {
        {I_GAME, N("Juegos"), S_HOME}, {I_BELL, N("Novedades"), S_NEWS}, {I_SYNC, N("Sincronizar"), S_MERGE}, {I_GEAR, N("Ajustes"), S_SETTINGS}};
    char n[12];
    uiShift(0, 0);
    uiRect(0, NAV_Y, 320, 240 - NAV_Y, COL_CARD);
    uiRect(0, NAV_Y, 320, 1, COL_SHADE);
    static float at = -1; // the coloured tab slides to the new one
    int now = g_app.screen == S_NEWS ? 1 : g_app.screen == S_SETTINGS ? 3 : 0;
    if (at < 0) at = now;
    uiEase(&at, now, 18);
    uiRound(at * 80 + 4, NAV_Y + 3, 72, 31, 9, themeOf(g_app.screen));
    for (int i = 0; i < 4; i++) {
        bool on = tabs[i].s == g_app.screen && at > i - 0.5f && at < i + 0.5f;
        float x = i * 80;
        u32 theme = i == 2 ? COL_LEAF : themeOf(tabs[i].s);
        uiIcon(tabs[i].icon, x + 32, NAV_Y + 4, 16, on ? COL_WHITE : theme);
        uiText(x + 40, NAV_Y + 20, 0.4f, on ? COL_WHITE : COL_DIM, CENTER, 76, T(tabs[i].text));
        if (i == 1 && g_newsCount && !g_app.newsSeen) {
            snprintf(n, sizeof(n), "%lu", g_newsCount);
            uiRound(x + 44, NAV_Y + 2, 16, 14, 7, COL_BAD);
            uiText(x + 52, NAV_Y + 2, 0.38f, COL_WHITE, CENTER, 0, n);
        }
    }
}

static void bigButton(const char *text)
{
    uiShift(0, 0);
    uiButton(8, NAV_Y + 1, 304, 30, COL_LEAF, text);
}

static void scrollbar(float y, float h, float top, u32 vis, u32 total)
{
    if (total <= vis) return;
    float k = h * vis / total;
    if (k < 14) k = 14;
    if (top < 0) top = 0;
    if (top > total - vis) top = total - vis;
    uiRound(313, y + (h - k) * top / (total - vis), 4, k, 2, COL_DIM);
}

static u32 glow(u32 color) { return uiMix(color, COL_WHITE, 0.18f * uiWave(1.6f)); } // around what is chosen

static u32 cardColor(float x, float y, float w, float h) // darker while it is being touched
{
    bool in = g_app.press.on && g_app.press.x >= x && g_app.press.x < x + w && g_app.press.y >= y && g_app.press.y < y + h;
    return in ? uiMix(COL_CARD, COL_LINE, 0.6f) : COL_CARD;
}

static void cell(u32 i, float top, int y0, int h, float *x, float *y)
{
    *x = 8 + (i % COLS) * 61;
    *y = y0 + (i / COLS - top) * h;
    h = h > 60 ? 58 : 56;
    uiRound(*x, *y + 1, 56, h, 7, COL_SHADE);
    uiRound(*x, *y, 56, h, 7, cardColor(*x, *y, 56, h));
}

static bool s_fresh; // the first frame of a screen: everything in its place, nothing comes from the last one

// What the grids and the lists have in common: they scroll smoothly, and the frame around what is chosen slides to it.
typedef struct { float top, x, y; } Glide;
static void glide(Glide *g, float top, u32 vis, float x, float y)
{
    if (s_fresh) { *g = (Glide){top, x, y}; return; }
    if (g_app.pan.on) g->top = g_app.pan.top; else uiEase(&g->top, top, 24);
    if (g_app.tapped) { g->x = x; g->y = y; }
    uiEase(&g->x, x, 30);
    uiEase(&g->y, y, 30);
    if (g_app.pan.on) return; // the frame goes with its row, even out of sight
    if (g->y < g->top) g->y = g->top; // when going fast, it doesn't leave the screen
    if (g->y > g->top + vis - 1) g->y = g->top + vis - 1;
}

static u32 firstRow(const Glide *g) { return g->top > 0 ? (u32)g->top : 0; }

static void gridBegin(Glide *g, u32 at, u32 top, int y0, int h)
{
    glide(g, top, GRID_VIS, at % COLS, at / COLS);
    uiClip(y0 - 4, GRID_VIS * h + 4);
}
// Above the cells: under them, it looked like something moving behind.
static void gridFrame(const Glide *g, int y0, int h)
{
    uiOutline(5 + g->x * 61, y0 + (g->y - g->top) * h - 3, 62, (h > 60 ? 58 : 56) + 6, 9, 3, glow(COL_MAIN));
}

static void tab(float x, bool on, u32 color, const char *name, u32 count)
{
    char s[40];
    uiRound(x, 2, 134, 20, 8, on ? color : COL_LINE);
    snprintf(s, sizeof(s), "%s  %lu", name, count);
    uiText(x + 67, 5, 0.43f, on ? COL_WHITE : COL_DIM, CENTER, 126, s);
}

// While the games are being read: their places, with a wave of light going through them.
static void gridEmpty(void)
{
    static float at;
    at += uiFrame();
    for (int i = 0; i < 2; i++) uiRound(24 + 138 * i, 2, 134, 20, 8, COL_LINE);
    for (int i = 0; i < COLS * GRID_VIS; i++) {
        float k = 0.5f + 0.5f * sinf(5 * at - 0.7f * (i % COLS + i / COLS));
        uiRound(8 + (i % COLS) * 61, GAMES_Y + (i / COLS) * GAMES_H, 56, 56, 7, uiMix(RGB(0xF8FBFE), COL_SOFT, k));
    }
}

// On opening the app, the games come up one after another. True if this one is there already, or on its way.
static bool popIn(u32 i, float x, float y)
{
    float k = (s_enter - 0.03f * (i % COLS + i / COLS)) / 0.22f;
    if (s_enter > 1) return true;
    uiShift(0, 0);
    if (k <= 0) return false;
    if (k < 1) uiZoom(x + 28, y + 28, k * (1 + 0.35f * sinf(3.1416f * k))); // a bit bigger on the way
    return true;
}

static void gridGames(void)
{
    char s[8];
    Icon icon;
    u32 color;
    float x, y;
    u32 from = sectionStart(), n = sectionCount();
    uiKey(I_L, 5, 6, COL_DIM);
    tab(24, !g_app.homebrew, COL_MAIN, T("Oficiales"), g_official);
    tab(162, g_app.homebrew, COL_MAIN, T("Homebrew y otros"), g_count - g_official);
    uiKey(I_R, 300, 6, COL_DIM);
    if (!n) { uiBuddy(124, 74, false); uiText(160, 132, 0.5f, COL_DIM, CENTER, 300, T("Aquí no hay nada")); }
    static Glide g;
    static bool homebrew;
    s_fresh |= homebrew != g_app.homebrew;
    homebrew = g_app.homebrew;
    if (n) gridBegin(&g, g_app.cursor - from, g_app.gridTop, GAMES_Y, GAMES_H);
    u32 first = firstRow(&g) * COLS, end = first + (GRID_VIS + 1) * COLS;
    for (u32 i = first; n && i < end; i++) // empty places, as in the HOME menu
        if ((i >= n || s_enter < 1) && i < (firstRow(&g) + GRID_VIS + (g_app.pan.on ? 1 : 0)) * COLS) uiRound(8 + (i % COLS) * 61, GAMES_Y + (i / COLS - g.top) * GAMES_H, 56, 56, 7, RGB(0xF8FBFE));
    for (u32 i = first; i < n && i < end; i++) {
        const Title *t = &g_titles[from + i];
        if (!popIn(i, 8 + (i % COLS) * 61, GAMES_Y + (i / COLS - g.top) * GAMES_H)) continue;
        cell(i, g.top, GAMES_Y, GAMES_H, &x, &y);
        bool on = g_app.screen == S_PICK ? t->pick : stateLook(t, &icon, &color, s, sizeof(s));
        gamesDrawIcon(t, x + 4, y + 4, 48, !on);
    }
    if (s_enter <= 1) uiShift(0, 0);
    if (n && s_enter > 0.25f) gridFrame(&g, GAMES_Y, GAMES_H);
    for (u32 i = first; i < n && i < end; i++) { // the marks, above the frame
        const Title *t = &g_titles[from + i];
        x = 8 + (i % COLS) * 61;
        y = GAMES_Y + (i / COLS - g.top) * GAMES_H;
        if (!popIn(i, x, y)) continue;
        bool on = stateLook(t, &icon, &color, s, sizeof(s));
        if (g_app.screen == S_PICK) { on = t->pick; icon = I_CHECK; color = COL_OK; }
        if (!t->installed) { // only on other consoles
            uiRound(x + 1, y + 1, 20, 18, 7, COL_CARD);
            uiIcon(I_CLOUD, x + 3, y + 2, 16, COL_DIM);
        }
        if (!on || (!t->installed && g_app.screen != S_PICK)) continue;
        uiRound(x + 37, y + 36, 22, 22, 11, COL_CARD);
        uiRound(x + 38, y + 37, 20, 20, 10, color);
        uiIcon(icon, x + 42, y + 41, 12, COL_WHITE);
    }
    if (s_enter <= 1) uiShift(0, 0);
    uiClip(0, 0);
    scrollbar(GAMES_Y, 172, g.top, GRID_VIS, (n + COLS - 1) / COLS);
}

static void gridDesigns(void)
{
    float x, y;
    static Glide g;
    gridBegin(&g, g_app.dcursor, g_app.dtop, PICS_Y, PICS_H);
    for (u32 i = firstRow(&g) * COLS; i < g_app.designCount && i < (firstRow(&g) + GRID_VIS + 1) * COLS; i++) {
        cell(i, g.top, PICS_Y, PICS_H, &x, &y);
        uiRound(x + 2, y + 2, 52, 54, 6, COL_SOFT);
        uiConsole(g_app.designs[i], x + 4, y + 5, 48);
    }
    gridFrame(&g, PICS_Y, PICS_H);
    uiClip(0, 0);
    scrollbar(8, 188, g.top, GRID_VIS, (g_app.designCount + COLS - 1) / COLS);
}

static void drawRows(void)
{
    static const char *const titles[] = {"", N("Juego"), N("Historial de partidas"), "", "", "", N("Reloj"), "", N("¿Qué partida conservas?"), N("Elige cómo"), N("¿Los sincronizamos?"), "", "", N("Repositorio"), N("¿Qué consola es esta?"), N("Idioma"), N("Luz"), N("Tus equipos")};
    PER_SCREEN(titles);
    float y0 = rowsY();
    u32 vis = visibleRows();
    if (titles[g_app.screen][0]) {
        uiRound(12, 9, 4, 14, 2, themeOf(g_app.screen));
        uiText(22, 7, 0.55f, COL_INK, LEFT, 284, T(titles[g_app.screen]));
    }
    if (!g_app.rowCount && g_app.screen == S_NEWS) {
        uiBuddy(124, 62, false);
        uiText(160, 118, 0.55f, COL_DIM, CENTER, 280, T("No hay novedades"));
    }
    static Glide g;
    static struct { int act; float on; } sw[32];
    glide(&g, g_app.rowTop, vis, 0, g_app.row);
    uiClip(y0, vis * (ROW_H + 1));
    for (u32 i = firstRow(&g); i < g_app.rowCount && i < firstRow(&g) + vis + 1; i++) {
        const Row *r = &g_rowsView[i];
        float y = y0 + (i - g.top) * (ROW_H + 1), tx = 48;
        uiRound(8, y + 3, 298, ROW_H - 5, 7, COL_SHADE);
        uiRound(8, y + 2, 298, ROW_H - 5, 7, cardColor(0, y, 320, ROW_H + 1));
        if (r->game) { gamesDrawIcon(r->game, 13, y + 5, 28, false); }
        else if (r->design > -2 && r->act != A_CONSOLE) { uiConsole(r->design, 13, y + 5, 28); }
        else { uiIcon(I_DOT, 14, y + 6, 26, r->color); uiIcon(r->icon, 19, y + 11, 16, COL_WHITE); }
        bool aside = r->act == A_CONSOLE && r->design > -2; // in the settings, its picture goes on the other side
        if (aside) uiConsole(r->design, 268, y + 5, 28);
        float right = r->sw ? 252 : r->pill ? 236 : aside ? 260 : 296;
        if (r->star) { uiIcon(I_STAR, right - 18, y + 9, 18, COL_WARN); right -= 22; }
        uiText(tx, y + (r->sub[0] ? 4 : 11), 0.5f, COL_INK, LEFT, right - tx, r->title);
        if (r->sub[0]) uiText(tx, y + 19, 0.42f, COL_DIM, LEFT, right - tx, r->sub);
        if (r->sw) {
            float to = r->sw == SW_ON, *on = &sw[i % 32].on;
            if (s_fresh || sw[i % 32].act != (int)r->act) { *on = to; sw[i % 32].act = r->act; }
            uiEase(on, to, 24);
            uiRound(260, y + 9, 36, 20, 10, uiMix(COL_LINE, COL_OK, *on));
            uiRound(262 + 16 * *on, y + 11, 16, 16, 8, COL_CARD);
        }
        if (r->pill) {
            uiRound(240, y + 9, 60, 20, 10, r->todo ? COL_PEACH : COL_SOFT);
            uiText(270, y + 12, 0.42f, r->todo ? COL_RUST : COL_MAIN, CENTER, 58, r->pill);
        }
    }
    if (g_app.rowCount) uiOutline(6, y0 + (g.y - g.top) * (ROW_H + 1), 302, ROW_H - 1, 9, 2, glow(themeOf(g_app.screen)));
    uiClip(0, 0);
    scrollbar(y0, vis * (ROW_H + 1), g.top, vis, g_app.rowCount);
}

static float s_ask; // how far the question has come out
static void drawAsk(void)
{
    const Ask *a = &g_app.ask;
    uiRect(0, 0, 320, 240, C2D_Color32(0x10, 0x1C, 0x2C, (u8)(0x99 * s_ask)));
    uiZoom(160, 120, 0.9f + 0.1f * s_ask);
    uiRound(16, 24, 288, 192, 12, COL_CARD);
    uiText(32, 36, 0.62f, COL_INK, LEFT, 256, a->title);
    uiWrap(32, 64, 0.5f, COL_DIM, 256, a->text);
    if (!a->run) { uiButton(98, 172, 124, 30, COL_LEAF, a->ok); return; }
    for (int i = 0; i < 2; i++) {
        bool on = a->yes == (i == 1);
        float x = i ? 164 : 32;
        if (on) { uiRound(x - 4, 168, 132, 40, 12, glow(COL_MAIN)); uiRound(x - 1, 171, 126, 34, 10, COL_CARD); }
        if (i) uiButton(x, 172, 124, 30, COL_LEAF, a->ok);
        else { uiRound(x, 172, 124, 32, 9, COL_SOFT); uiText(x + 62, 180, 0.52f, COL_MAIN, CENTER, 116, a->no ? a->no : T("Cancelar")); }
    }
}

static void drawWait(const char *title, const char *sub)
{
    uiCard(40, 54, 240, 124, 12);
    uiBuddy(124, 68, false);
    for (int i = 0; i < 2; i++) uiIcon(i ? I_DOWN : I_UP, i ? 206 : 90, 84 + (i ? 8 : -8) * uiWave(1.2f) + (i ? -4 : 4), 24, i ? COL_LEAF : COL_MAIN);
    uiText(160, 128, 0.55f, COL_INK, CENTER, 224, title);
    if (sub) uiText(160, 150, 0.45f, COL_DIM, CENTER, 224, sub);
}

// It has to be held: the ring closes around the button, and opens again if it is let go.
static void cancelButton(void)
{
    float hold = g_app.pass.hold, y = NAV_Y + 1;
    if (g_app.pass.stopping) { uiButton(8, y, 304, 30, COL_DIM, T("Cancelando...")); return; }
    u32 color = uiMix(COL_MAIN, COL_BAD, hold);
    uiButton(8, y, 304, 30, color, "");
    float x = 174 - uiText(174, y + 7, 0.52f, COL_WHITE, CENTER, 250, T("Mantén para cancelar")) / 2 - 20;
    uiRing(x, y + 15, 11.5f, 3, 1, uiMix(color, COL_WHITE, 0.25f));
    uiRing(x, y + 15, 11.5f, 3, hold, COL_WHITE);
    uiKey(I_B, x - 6.5f, y + 8.5f, COL_WHITE);
}

#define TINY 8 // small icons per row
static void gridPass(void)
{
    static float scroll;
    char s[64];
    u32 n = g_app.pass.total, at = (u32)g_app.pass.shown, rows = (n + TINY - 1) / TINY;
    // The row under way, second from the top: what is done goes out of the way.
    u32 top = at / TINY ? at / TINY - 1 : 0;
    if (top + 4 > rows) top = rows > 4 ? rows - 4 : 0;
    if (!g_app.pass.shown) scroll = 0;
    uiEase(&scroll, top, 9);
    snprintf(s, sizeof(s), T("Juego %lu de %lu"), at < n ? at + 1 : n, n);
    uiText(160, 6, 0.55f, COL_INK, CENTER, 300, g_app.pass.total ? s : T("Sincronizando..."));
    uiClip(27, 174);
    for (u32 i = (u32)scroll * TINY; i < n && i < ((u32)scroll + 5) * TINY; i++) {
        Title *t = &g_titles[g_app.pass.order[i]];
        float x = 11 + (i % TINY) * 38, y = 32 + (i / TINY - scroll) * 42;
        bool cur = at == i, done = i < at;
        if (cur) { uiRound(x - 3, y - 3, 38, 38, 7, glow(COL_MAIN)); uiRound(x - 1, y - 1, 34, 34, 5, COL_CARD); }
        gamesDrawIcon(t, x, y, 32, !done && !cur);
        Icon icon;
        u32 color;
        char text[200];
        if (cur && g_app.pass.size && i == g_app.pass.done) { icon = g_app.pass.doing == DOING_DOWN ? I_DOWN : I_UP; color = g_app.pass.doing == DOING_DOWN ? COL_LEAF : COL_MAIN; }
        else if (!done) continue;
        else if (t->st.status == ST_NONE) { icon = I_CHECK; color = COL_DIM; }
        else stateLook(t, &icon, &color, text, sizeof(text));
        uiEase(&t->pop, 1, 14);
        float k = t->pop * (1 + 0.5f * sinf(3.1416f * t->pop)); // a bit bigger on the way
        uiIcon(I_DOT, x + 27 - 8 * k, y + 27 - 8 * k, 16 * k, COL_CARD);
        uiIcon(I_DOT, x + 27 - 7 * k, y + 27 - 7 * k, 14 * k, color);
        uiIcon(icon, x + 27 - 6 * k, y + 27 - 6 * k, 12 * k, COL_WHITE);
    }
    uiClip(0, 0);
    scrollbar(32, 168, scroll, 4, rows);
    if (!g_app.pass.ending) cancelButton();
}

static void gridLight(void)
{
    static float fx, fy, fw, fh;
    int x, y, w, h;
    float now = osGetTime() % 100000 / 1000.0f;
    u32 ink = lightInk(g_app.lightSeen.color);
    uiRound(12, 9, 4, 14, 2, themeOf(S_LIGHT));
    uiText(22, 7, 0.55f, COL_INK, LEFT, 284, T("Luz"));
    for (u32 i = 0; i < g_app.rowCount; i++) {
        const Row *r = &g_rowsView[i];
        bool mode = r->act == A_LIGHTMODE, on = r->value == (mode ? g_app.light.mode : g_app.light.color);
        lightCell(i, &x, &y, &w, &h);
        uiCard(x, y, w, h - 2, 8);
        if (mode) { // each one doing its own, all the time
            float k = sinf(3.1416f * now / 4), t = fmodf(now, 2);
            k = r->value == LIGHT_BREATH ? k * k : r->value == LIGHT_BLINK && (t < 0.19f || (t > 0.47f && t < 0.66f));
            if (k > 0) uiRound(x + w / 2 - 25, y + 12, 50, 18, 9, uiMix(COL_CARD, ink, 0.3f * k));
            uiRound(x + w / 2 - 21, y + 16, 42, 10, 5, uiMix(COL_LINE, ink, k));
        } else {
            uiRound(x + 5, y + 5, w - 10, h - 27, 5, r->color);
        }
        uiText(x + w / 2, y + h - 19, 0.42f, on ? COL_INK : COL_DIM, CENTER, w - 6, r->title);
        if (on) {
            int cx = x + w - 12, cy = y + 12;
            uiIcon(I_DOT, cx - 10, cy - 10, 20, COL_CARD);
            uiIcon(I_DOT, cx - 8, cy - 8, 16, COL_OK);
            uiIcon(I_CHECK, cx - 6, cy - 6, 12, COL_WHITE);
        }
    }
    if (g_app.row >= g_app.rowCount) return;
    lightCell(g_app.row, &x, &y, &w, &h);
    if (s_fresh) { fx = x; fy = y; fw = w; fh = h; }
    if (g_app.tapped) { fx = x - 5; fy = y - 5; fw = w + 10; fh = h + 10; } // and closes in on it
    uiEase(&fx, x, 24); uiEase(&fy, y, 24); uiEase(&fw, w, 24); uiEase(&fh, h, 24);
    uiOutline(fx - 2, fy - 2, fw + 4, fh + 2, 10, 3, glow(themeOf(S_LIGHT)));
}

static void drawBottom(void)
{
    char s[128];
    u32 n = 0;
    if (g_app.boot.on) { if (g_app.boot.home) { gridEmpty(); nav(); } return; }
    if (g_app.syncing) {
        if (g_app.pass.known) gridPass();
        else {
            drawWait(T("Sincronizando..."), T("No apagues la consola"));
            cancelButton();
        }
        if (g_app.ask.open) { drawAsk(); uiShift(0, 0); }
        return;
    }
    if (g_app.busy) {
        if (g_upDone) snprintf(s, sizeof(s), T("%lu KB. No apagues la consola"), g_upDone / 1024);
        drawWait(g_app.busy, g_upDone ? s : NULL);
        return;
    }
    if (g_app.screen != S_HOME || s_enter > 1) uiShift(32 * s_slide, 0);
    switch (g_app.screen) {
    case S_HOME: gridGames(); nav(); break;
    case S_PICK:
        for (u32 i = 0; i < g_count; i++) n += g_titles[i].pick;
        snprintf(s, sizeof(s), n == 1 ? T("Continuar con 1 juego") : T("Continuar con %lu juegos"), n);
        gridGames();
        bigButton(s);
        break;
    case S_LIGHT: gridLight(); break;
    case S_DESIGN: gridDesigns(); bigButton(T("Esta es mi consola")); break;
    case S_MERGE: drawRows(); bigButton(T("Empezar")); break;
    case S_NEWS:
    case S_SETTINGS: drawRows(); nav(); break;
    case S_GHCODE:
        uiText(160, 24, 0.55f, COL_DIM, CENTER, 300, T("Tu código"));
        uiRound(24, 52, 272, 64, 12, COL_CARD);
        if (g_ghCode[0]) uiText(160, 66, 1.1f, COL_MAIN, CENTER, 260, g_ghCode); else uiSpinner(160, 84, 32, COL_MAIN);
        uiWrap(28, 132, 0.48f, COL_DIM, 270, g_ghCode[0] ? T("Válido durante 15 minutos. Al confirmarlo en GitHub, esta pantalla avanza sola: no cierres la app.") :
               T("Pidiéndolo a GitHub..."));
        bigButton(T("Cancelar"));
        break;
    case S_SCAN:
        uiIcon(I_QR, 128, 40, 64, COL_MAIN);
        uiText(160, 118, 0.6f, COL_INK, CENTER, 300, T("Apunta al código QR del PC"));
        uiWrap(28, 144, 0.48f, g_app.status[0] ? g_app.statusColor : COL_DIM, 270, g_app.status[0] ? g_app.status :
               T("Usa la cámara exterior, a unos 40 cm. Se lee solo cuando cabe entero y se ve nítido."));
        bigButton(T("Volver"));
        break;
    default: drawRows();
    }
    uiShift(0, 0);
    if (g_app.ask.open) { drawAsk(); uiShift(0, 0); }
}

// How deep each screen is: going in, the new one comes from the right; going back, from the left.
static int depth(Screen s)
{
    return s == S_HOME ? 0 : s == S_NEWS ? 1 : s == S_SETTINGS ? 2 : s == S_HISTORY || s == S_DESIGN || s == S_SCAN || s == S_GHCODE || s == S_GHREPO ? 5 : 4;
}

void draw(void)
{
    static int last = -1;
    int now = g_app.boot.on ? 102 : g_app.syncing ? 100 : g_app.busy ? 101 : (int)g_app.screen;
    s_fresh = now != last;
    if (s_fresh && last == 102) { s_slide = 1; s_enter = 0; }
    else if (s_fresh && last >= 0) s_slide = now >= 100 || last >= 100 ? 0 : depth(now) > depth(last) ? 1 : -1;
    last = now;
    uiEase(&s_slide, 0, 16);
    s_enter += uiFrame();
    uiEase(&g_app.boot.shown, g_app.boot.goal, 9);
    if (!g_app.ask.open || g_app.boot.on) s_ask = 0;
    uiEase(&s_ask, g_app.ask.open, 18);
#ifdef SS_FPS // how smooth each screen has been, in /3ds/SaveSync/fps.txt
    static u32 frames, late;
    static u64 since, before;
    static float cpu;
    static int of;
    u64 t = svcGetSystemTick();
    if (before && t - before > SYSCLOCK_ARM11 / 45) late++;
    before = t;
    cpu += C3D_GetProcessingTime();
    if (s_fresh) {
        FILE *f = frames > 20 ? fopen(SD("/3ds/SaveSync/fps.txt"), "a") : NULL;
        if (f) {
            fprintf(f, "screen %d: %.1f fps, %lu of %lu late, %.1f ms of CPU\n", of, (float)frames * SYSCLOCK_ARM11 / (t - since), late, frames, cpu / frames);
            fclose(f);
        }
        frames = late = 0;
        cpu = 0;
        of = now;
        since = before = svcGetSystemTick();
    }
    frames++;
#endif
    uiBegin();
    drawTop();
    uiShift(0, 0);
    uiBottom();
    drawBottom();
    uiEnd();
}
