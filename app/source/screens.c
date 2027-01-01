#include "app.h"
#include "folder.h"
#include "ghapp.h"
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
    case S_SETTINGS: case S_CLOCK: case S_LANG: case S_SERVER: case S_SCAN: case S_GHCODE: case S_GHREPO: return COL_GRAPE;
    default: return COL_MAIN;
    }
}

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
    uiIcon(icon, 111, 123, 14, COL_WHITE);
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
    uiIcon(icon, 23, y + 3, 14, COL_WHITE);
    uiText(48, y + 2, 0.5f, COL_INK, LEFT, 262, text);
}

static void pill(float x, float y, float w, float h, float r, u32 color)
{
    if (r < 1.5f) uiRect(x, y, w, h, color); else uiRound(x, y, w, h, r, color);
}

// A section for each game, in the order of the grid. The one under way is wider, and fills up.
static void passBar(float x, float y, float w, float h)
{
    u32 n = g_app.pass.total;
    if (!n) return;
    bool going = false;
    for (u32 i = 0; i < g_count; i++) going |= g_titles[i].pass && (u32)g_titles[i].id == g_app.pass.tid && g_app.pass.tid;
    float gap = n > 90 ? 0 : n > 45 ? 1 : 2, each = (w - gap * (n - 1)) / n, wide = going && each < 44 && n > 1 ? 44 : each;
    if (n > 1 && going) each = (w - gap * (n - 1) - wide) / (n - 1);
    for (u32 i = 0; i < g_count; i++) {
        const Title *t = &g_titles[i];
        if (!t->pass) continue;
        bool now = (u32)t->id == g_app.pass.tid && g_app.pass.tid;
        float k = now ? wide : each;
        u32 color = t->st.status == ST_ERROR ? COL_BAD : ssIsConflict(t->st.status) ? COL_WARN : t->st.status == ST_UPLOAD || t->st.status == ST_DOWNLOAD ? COL_DIM : COL_LEAF;
        float r = k < 12 ? k / 2 : 6;
        pill(x, y, k, h, r, now ? uiMix(COL_SOFT, COL_MAIN, 0.15f + 0.1f * uiWave(1.2f)) : t->pass == PASS_DONE ? color : COL_LINE);
        if (now && g_app.pass.moved && g_app.pass.size)
            pill(x, y, 2 * r + (k - 2 * r) * g_app.pass.moved / g_app.pass.size, h, r, g_app.pass.doing == DOING_DOWN ? COL_LEAF : COL_MAIN);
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
    if (t) gamesDrawIcon(t, 36, 66, 48, false); else uiSpinner(60, 90, 32, COL_MAIN);
    uiText(108, 54, 0.62f, COL_INK, LEFT, 268, t ? t->name : T("Buscando cambios..."));
    if (t) {
        u32 color = !moving ? COL_DIM : up ? COL_MAIN : COL_LEAF;
        uiRound(108, 79, 20, 20, 10, color);
        uiIcon(!moving ? I_SYNC : up ? I_UP : I_DOWN, 111, 82, 14, COL_WHITE);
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
    if (g_app.pass.stuck) { uiIcon(I_WARN, 20, 184, 20, COL_WARN); uiWrap(48, 184, 0.5f, COL_WARN, 330, T("Lleva un rato sin avanzar. Comprueba la red wifi.")); }
    else if (g_app.pass.first) { uiIcon(I_CLOUD, 20, 184, 20, COL_MAIN); uiWrap(48, 180, 0.5f, COL_DIM, 330, T("La primera vez tarda más, porque se sube todo. Deja la consola cargando.")); }
    else { uiIcon(I_CLOUD, 20, 184, 20, COL_MAIN); uiWrap(48, 184, 0.5f, COL_DIM, 330, T("Puedes cancelar cuando quieras: no se pierde nada.")); }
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
    };
    const Title *t = cur();
    Screen s = g_app.screen;
    const Row *r = g_app.rowCount ? &g_rowsView[g_app.row] : NULL;
    if (s == S_SCAN) { drawScan(); return; }
    header();
    if (g_app.syncing && g_app.pass.known) { cardPass(); return; }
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
    uiRect(0, 214, 400, 26, COL_CARD);
    uiRect(0, 214, 400, 1, COL_SHADE);
    uiText(200, 219, 0.45f, COL_DIM, CENTER, 390, g_app.ask.open ? g_app.ask.run ? T("\uE000 Elegir   \uE001 Cancelar") : T("\uE000 Entendido") : T(hints[s]));
}

// ---- Bottom screen ----

static void nav(void)
{
    static const struct { Icon icon; const char *text; Screen s; } tabs[] = {
        {I_GAME, N("Juegos"), S_HOME}, {I_BELL, N("Novedades"), S_NEWS}, {I_SYNC, N("Sincronizar"), S_MERGE}, {I_GEAR, N("Ajustes"), S_SETTINGS}};
    char n[12];
    uiRect(0, NAV_Y, 320, 240 - NAV_Y, COL_CARD);
    uiRect(0, NAV_Y, 320, 1, COL_SHADE);
    for (int i = 0; i < 4; i++) {
        bool on = tabs[i].s == g_app.screen;
        float x = i * 80;
        u32 theme = i == 2 ? COL_LEAF : themeOf(tabs[i].s);
        if (on) uiRound(x + 4, NAV_Y + 3, 72, 31, 9, theme);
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
    uiButton(8, NAV_Y + 1, 304, 30, COL_LEAF, text);
}

static void scrollbar(float y, float h, u32 top, u32 vis, u32 total)
{
    if (total <= vis) return;
    float k = h * vis / total;
    if (k < 14) k = 14;
    uiRound(313, y + (h - k) * top / (total - vis), 4, k, 2, COL_DIM);
}

static u32 glow(u32 color) { return uiMix(color, COL_WHITE, 0.18f * uiWave(1.6f)); } // around what is chosen

static void cell(u32 i, u32 top, bool on, int y0, int h, float *x, float *y)
{
    *x = 8 + (i % COLS) * 61;
    *y = y0 + (i / COLS - top) * h;
    h = h > 60 ? 58 : 56;
    if (on) uiRound(*x - 3, *y - 3, 62, h + 6, 9, glow(COL_MAIN));
    else uiRound(*x, *y + 1, 56, h, 7, COL_SHADE);
    uiRound(*x, *y, 56, h, 7, COL_CARD);
}

static void tab(float x, bool on, u32 color, const char *name, u32 count)
{
    char s[40];
    uiRound(x, 2, 134, 20, 8, on ? color : COL_LINE);
    snprintf(s, sizeof(s), "%s  %lu", name, count);
    uiText(x + 67, 5, 0.43f, on ? COL_WHITE : COL_DIM, CENTER, 126, s);
}

static void gridGames(void)
{
    char s[8];
    Icon icon;
    u32 color;
    float x, y;
    u32 from = sectionStart(), n = sectionCount();
    uiText(5, 4, 0.5f, COL_DIM, LEFT, 20, "\uE004");
    tab(24, !g_app.homebrew, COL_MAIN, T("Oficiales"), g_official);
    tab(162, g_app.homebrew, COL_MAIN, T("Homebrew y otros"), g_count - g_official);
    uiText(315, 4, 0.5f, COL_DIM, RIGHT, 20, "\uE005");
    if (!n) { uiBuddy(124, 74, false); uiText(160, 132, 0.5f, COL_DIM, CENTER, 300, T("Aquí no hay nada")); }
    for (u32 i = g_app.gridTop * COLS; n && i < (g_app.gridTop + GRID_VIS) * COLS; i++) // empty places, as in the HOME menu
        if (i >= n) uiRound(8 + (i % COLS) * 61, GAMES_Y + (i / COLS - g_app.gridTop) * GAMES_H, 56, 56, 7, RGB(0xF8FBFE));
    for (u32 i = g_app.gridTop * COLS; i < n && i < (g_app.gridTop + GRID_VIS) * COLS; i++) {
        const Title *t = &g_titles[from + i];
        cell(i, g_app.gridTop, from + i == g_app.cursor, GAMES_Y, GAMES_H, &x, &y);
        bool on = stateLook(t, &icon, &color, s, sizeof(s));
        if (g_app.screen == S_PICK) { on = t->pick; icon = I_CHECK; color = COL_OK; }
        gamesDrawIcon(t, x + 4, y + 4, 48, !on);
        if (!t->installed) { // only on other consoles
            uiRound(x + 1, y + 1, 20, 18, 7, COL_CARD);
            uiIcon(I_CLOUD, x + 3, y + 2, 16, COL_DIM);
        }
        if (!on || (!t->installed && g_app.screen != S_PICK)) continue;
        uiRound(x + 37, y + 36, 22, 22, 11, COL_CARD);
        uiRound(x + 39, y + 38, 18, 18, 9, color);
        uiIcon(icon, x + 41, y + 40, 14, COL_WHITE);
    }
    scrollbar(GAMES_Y, 172, g_app.gridTop, GRID_VIS, (n + COLS - 1) / COLS);
}

static void gridDesigns(void)
{
    float x, y;
    for (u32 i = g_app.dtop * COLS; i < g_app.designCount && i < (g_app.dtop + GRID_VIS) * COLS; i++) {
        cell(i, g_app.dtop, i == g_app.dcursor, PICS_Y, PICS_H, &x, &y);
        uiRound(x + 2, y + 2, 52, 54, 6, COL_SOFT);
        uiConsole(g_app.designs[i], x + 4, y + 5, 48);
    }
    scrollbar(8, 188, g_app.dtop, GRID_VIS, (g_app.designCount + COLS - 1) / COLS);
}

static void drawRows(void)
{
    static const char *const titles[] = {"", N("Juego"), N("Historial de partidas"), "", "", "", N("Reloj"), "", N("¿Qué partida conservas?"), N("Elige cómo"), N("¿Los sincronizamos?"), "", "", N("Repositorio"), N("¿Qué consola es esta?"), N("Idioma")};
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
    for (u32 i = g_app.rowTop; i < g_app.rowCount && i < g_app.rowTop + vis; i++) {
        const Row *r = &g_rowsView[i];
        float y = y0 + (i - g_app.rowTop) * (ROW_H + 1), tx = 48;
        if (i == g_app.row) uiRound(6, y, 302, ROW_H - 1, 9, glow(themeOf(g_app.screen)));
        else uiRound(8, y + 3, 298, ROW_H - 5, 7, COL_SHADE);
        uiRound(8, y + 2, 298, ROW_H - 5, 7, COL_CARD);
        if (r->game) { gamesDrawIcon(r->game, 13, y + 5, 28, false); }
        else if (r->design > -2) { uiConsole(r->design, 13, y + 5, 28); }
        else { uiRound(14, y + 7, 24, 24, 12, r->color); uiIcon(r->icon, 19, y + 12, 14, COL_WHITE); }
        float right = r->sw ? 252 : r->pill ? 236 : 296;
        if (r->star) { uiIcon(I_STAR, right - 18, y + 9, 18, COL_WARN); right -= 22; }
        uiText(tx, y + (r->sub[0] ? 4 : 11), 0.5f, COL_INK, LEFT, right - tx, r->title);
        if (r->sub[0]) uiText(tx, y + 19, 0.42f, COL_DIM, LEFT, right - tx, r->sub);
        if (r->sw) {
            uiRound(260, y + 9, 36, 20, 10, r->sw == SW_ON ? COL_OK : COL_LINE);
            uiRound(r->sw == SW_ON ? 278 : 262, y + 11, 16, 16, 8, COL_CARD);
        }
        if (r->pill) {
            uiRound(240, y + 9, 60, 20, 10, r->todo ? COL_PEACH : COL_SOFT);
            uiText(270, y + 12, 0.42f, r->todo ? COL_RUST : COL_MAIN, CENTER, 58, r->pill);
        }
    }
    scrollbar(y0, vis * (ROW_H + 1), g_app.rowTop, vis, g_app.rowCount);
}

static void drawAsk(void)
{
    const Ask *a = &g_app.ask;
    uiRect(0, 0, 320, 240, C2D_Color32(0x10, 0x1C, 0x2C, 0x99));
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
    uiText(x, y + 7, 0.52f, COL_WHITE, CENTER, 0, "\uE001");
}

#define TINY 8 // small icons per row
static void gridPass(void)
{
    static u32 top;
    char s[64];
    u32 n = 0, at = 0, k = 0, rows = (g_app.pass.total + TINY - 1) / TINY;
    for (u32 i = 0; i < g_count; i++) {
        if (!g_titles[i].pass) continue;
        if (g_app.pass.tid && (u32)g_titles[i].id == g_app.pass.tid) at = n + 1;
        n++;
    }
    if (at) { u32 row = (at - 1) / TINY; if (row < top) top = row; if (row >= top + 4) top = row - 3; }
    if (top + 4 > rows) top = rows > 4 ? rows - 4 : 0;
    u32 now = g_app.pass.done + (at != 0);
    snprintf(s, sizeof(s), T("Juego %lu de %lu"), now ? now : 1, g_app.pass.total);
    uiText(160, 6, 0.55f, COL_INK, CENTER, 300, g_app.pass.total ? s : T("Sincronizando..."));
    for (u32 i = 0; i < g_count; i++) {
        const Title *t = &g_titles[i];
        if (!t->pass) continue;
        u32 j = k++;
        if (j / TINY < top || j / TINY >= top + 4) continue;
        float x = 11 + (j % TINY) * 38, y = 32 + (j / TINY - top) * 42;
        bool cur = at == j + 1;
        if (cur) { uiRound(x - 3, y - 3, 38, 38, 7, glow(COL_MAIN)); uiRound(x - 1, y - 1, 34, 34, 5, COL_CARD); }
        gamesDrawIcon(t, x, y, 32, t->pass == PASS_WAIT && !cur);
        Icon icon;
        u32 color;
        char text[200];
        if (cur && g_app.pass.size) { icon = g_app.pass.doing == DOING_DOWN ? I_DOWN : I_UP; color = g_app.pass.doing == DOING_DOWN ? COL_LEAF : COL_MAIN; }
        else if (t->pass != PASS_DONE) continue;
        else if (t->st.status == ST_NONE) { icon = I_CHECK; color = COL_DIM; }
        else stateLook(t, &icon, &color, text, sizeof(text));
        uiRound(x + 19, y + 19, 16, 16, 8, COL_CARD);
        uiRound(x + 20, y + 20, 14, 14, 7, color);
        uiIcon(icon, x + 22, y + 22, 10, COL_WHITE);
    }
    scrollbar(32, 168, top, 4, rows);
    cancelButton();
}

static void drawBottom(void)
{
    char s[128];
    u32 n = 0;
    if (g_app.syncing) {
        if (g_app.pass.known) gridPass();
        else {
            drawWait(T("Sincronizando..."), T("No apagues la consola"));
            cancelButton();
        }
        if (g_app.ask.open) drawAsk();
        return;
    }
    if (g_app.busy) {
        if (g_upDone) snprintf(s, sizeof(s), T("%lu KB. No apagues la consola"), g_upDone / 1024);
        drawWait(g_app.busy, g_upDone ? s : NULL);
        return;
    }
    switch (g_app.screen) {
    case S_HOME: gridGames(); nav(); break;
    case S_PICK:
        for (u32 i = 0; i < g_count; i++) n += g_titles[i].pick;
        snprintf(s, sizeof(s), n == 1 ? T("Continuar con 1 juego") : T("Continuar con %lu juegos"), n);
        gridGames();
        bigButton(s);
        break;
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
    if (g_app.ask.open) drawAsk();
}

void draw(void)
{
    uiBegin();
    drawTop();
    uiBottom();
    drawBottom();
    uiEnd();
}

void drawLoading(u32 done, u32 total)
{
    uiBegin();
    header();
    uiBuddy(164, 62, false);
    uiText(200, 120, 0.6f, COL_INK, CENTER, 0, T("Leyendo tus juegos..."));
    uiRound(80, 150, 240, 8, 4, COL_CARD);
    float w = total ? 240.0f * done / total : 0;
    if (w > 8) uiRound(80, 150, w, 8, 4, COL_LEAF);
    uiBottom();
    uiEnd();
}
