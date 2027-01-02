#include "games.h"
#include "sha256.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "folder.h"
#include "plat.h"
#include "ui.h"
#include "cloud.h"
#include "lang.h"

#define SMDH_SIZE     0x36C0
#define SMDH_ICON_OFF 0x24C0

Title *g_titles;
u32 g_count, g_official;
SsGameList g_sel;
SsConfig g_cfg;
bool g_paired;
Device g_devices[MAX_DEVICES];
u32 g_deviceCount;
volatile bool g_closing;
int g_me = -1;
News g_news[40];
u32 g_newsCount, g_newsSince;
static u32 s_cap;

u32 localNow(void) { return (u32)(osGetTime() / 1000 - 2208988800ULL); } // the 3DS clock runs on local time

static u8 s_smdh[SMDH_SIZE];
static const Tex3DS_SubTexture s_sub = {48, 48, 0.0f, 1.0f, 48 / 64.0f, 1.0f - 48 / 64.0f};

static bool readSmdhTo(u64 tid, u8 *out)
{
    static const u32 filePath[5] = {0, 0, 2, 0x6E6F6369 /* "icon" */, 0};
    u32 arcPath[4] = {(u32)tid, (u32)(tid >> 32), MEDIATYPE_SD, 0};
    FS_Path arc = {PATH_BINARY, sizeof(arcPath), arcPath};
    FS_Path file = {PATH_BINARY, sizeof(filePath), filePath};
    Handle f;
    u32 got = 0;
    if (R_FAILED(FSUSER_OpenFileDirectly(&f, ARCHIVE_SAVEDATA_AND_CONTENT, arc, file, FS_OPEN_READ, 0)))
        return false;
    Result res = FSFILE_Read(f, &got, 0, out, SMDH_SIZE); // always whole and from 0
    FSFILE_Close(f);
    return R_SUCCEEDED(res) && got == SMDH_SIZE && memcmp(out, "SMDH", 4) == 0;
}
static bool readSmdh(u64 tid) { return readSmdhTo(tid, s_smdh); }

bool readIcon(u64 tid, u16 out[48 * 48])
{
    u8 *b = malloc(SMDH_SIZE);
    bool ok = b && readSmdhTo(tid, b);
    if (ok) memcpy(out, b + SMDH_ICON_OFF, ICON_BYTES);
    free(b);
    return ok;
}

static bool smdhName(int lang, char *out, size_t cap)
{
    u16 raw[0x41];
    memcpy(raw, s_smdh + 8 + lang * 0x200, 0x80);
    raw[0x40] = 0;
    if (raw[0] == 0) return false;
    ssize_t n = utf16_to_utf8((u8 *)out, raw, cap - 1);
    if (n <= 0) return false;
    if ((size_t)n > cap - 1) n = cap - 1;
    out[n] = '\0';
    for (char *c = out; *c; c++) if (*c == '\n' || *c == '\r') *c = ' ';
    return true;
}

// In grey if the game isn't installed here.
static void loadIcon(Title *t, const u16 *src, bool grey)
{
    if (!C3D_TexInit(&t->tex, 64, 64, GPU_RGB565)) return;
    // The icon already comes in 8x8 blocks like textures; it is copied in strips.
    u16 *dst = (u16 *)t->tex.data;
    memset(dst, 0, t->tex.size);
    for (int y = 0; y < 48; y += 8) memcpy(dst + y * 64, src + y * 48, 48 * 8 * 2);
    if (grey) for (u32 i = 0; i < t->tex.size / 2; i++) {
        u32 r = dst[i] >> 11 << 3, g = (dst[i] >> 5 & 63) << 2, b = (dst[i] & 31) << 3, l = 56 + (r * 77 + g * 150 + b * 29) * 3 / 1024;
        dst[i] = l >> 3 << 11 | l >> 2 << 5 | l >> 3;
    }
    C3D_TexSetFilter(&t->tex, GPU_LINEAR, GPU_LINEAR);
    C3D_TexFlush(&t->tex);
    t->icon = true;
}

// A save the game has only just prepared, with nothing inside, is not a save.
static bool isBlank(FS_Archive a)
{
    static FS_DirectoryEntry ent;
    Handle d;
    u32 got = 1;
    if (R_FAILED(FSUSER_OpenDirectory(&d, a, fsMakePath(PATH_ASCII, "/")))) return false;
    bool blank = R_SUCCEEDED(FSDIR_Read(d, &got, 1, &ent)) && got == 0;
    FSDIR_Close(d);
    return blank;
}

// Only opens the save to know whether there is anything; reads and writes nothing inside.
static SaveState checkSave(u64 tid)
{
    u32 path[3] = {MEDIATYPE_SD, (u32)tid, (u32)(tid >> 32)};
    FS_Path p = {PATH_BINARY, sizeof(path), path};
    FS_Archive a;
    if (ssFolder(tid)) {
        int files = plFolderFiles(tid);
        return files < 0 ? SAVE_UNKNOWN : files ? SAVE_YES : SAVE_NO;
    }
    Result res = FSUSER_OpenArchive(&a, ARCHIVE_USER_SAVEDATA, p);
    if (R_SUCCEEDED(res)) {
        bool blank = isBlank(a);
        FSUSER_CloseArchive(a);
        return blank ? SAVE_NO : SAVE_YES;
    }
    return SS_NO_SAVE(res) ? SAVE_NO : SAVE_UNKNOWN;
}

static int cmpTitle(const void *a, const void *b)
{
    const Title *x = a, *y = b;
    if (ssIsOfficial(x->id) != ssIsOfficial(y->id)) return ssIsOfficial(x->id) ? -1 : 1; // two sections
    bool sx = gamesChosen(x) || x->pick, sy = gamesChosen(y) || y->pick;
    if (sx != sy) return sx ? -1 : 1; // selected ones first
    if (x->installed != y->installed) return x->installed ? -1 : 1;
    if ((x->save == SAVE_NO) != (y->save == SAVE_NO)) return x->save == SAVE_NO ? 1 : -1;
    return strcasecmp(x->name, y->name);
}

// The date of the file may stay as it was when the game saves (seen on a console), so what counts is
// the last time the game was closed according to the console's activity log.
static void datesFromHistory(void)
{
    static PtmPlayEvent ev[512];
    s32 total = 0, start = 0, end = 0;
    bool need = false;
    for (u32 i = 0; i < g_count; i++) need |= g_titles[i].save == SAVE_YES;
    if (!need || R_FAILED(ptmPlaysInit())) return;
    if (R_SUCCEEDED(PTMPLAYS_GetPlayHistorySize(&total)) && R_SUCCEEDED(PTMPLAYS_GetPlayHistoryStart(&start)) &&
        total > 0 && total <= (s32)PTM_MAX_PLAY_EVENTS) {
        for (s32 done = 0; done < total; done += 512) {
            s32 n = total - done > 512 ? 512 : total - done;
            memset(ev, 0, sizeof(ev));
            if (R_FAILED(PTMPLAYS_GetPlayHistory(&end, ev, (start + done) % PTM_MAX_PLAY_EVENTS, n))) break;
            for (s32 k = 0; k < n; k++) {
                if (ev[k].type != PTMPLAYEVENT_APPLICATION_EXIT) continue;
                Title *t = gamesFind(ptmGetPlayEventTitleId(ev[k]));
                u32 when = ev[k].minutesSince2000 * 60 + 946684800u;
                if (t && t->save == SAVE_YES && when >= t->saved && when > 1300000000u && when <= localNow() + 86400) {
                    t->saved = when;
                    t->played = true;
                }
            }
        }
    }
    ptmPlaysExit();
}

void gamesLoad(void (*progress)(u32, u32))
{
    // Only MEDIATYPE_SD: cartridges carry their own save.
    u32 total = 0, got = 0;
    u8 lang = CFG_LANGUAGE_EN;
    if (R_FAILED(AM_GetTitleCount(MEDIATYPE_SD, &total)) || total == 0) return;
    u64 *ids = malloc(total * sizeof(u64));
    s_cap = total + 64;
    g_titles = calloc(s_cap, sizeof(Title));
    if (!ids || !g_titles || R_FAILED(AM_GetTitleList(&got, MEDIATYPE_SD, total, ids))) { free(ids); return; }
    CFGU_GetSystemLanguage(&lang);

    for (u32 i = 0; i < got && !g_closing; i++) {
        if ((i & 3) == 0) progress(i, got);
        if (!ssIsGameTitle(ids[i])) continue;
        Title *t = &g_titles[g_count];
        t->id = ids[i];
        bool smdh = readSmdh(t->id);
        if (smdh) loadIcon(t, (const u16 *)(s_smdh + SMDH_ICON_OFF), false);
        t->installed = true;
        t->cloud.design = -1;
        if (!smdh || !(smdhName(lang, t->name, sizeof(t->name)) ||
                       smdhName(CFG_LANGUAGE_EN, t->name, sizeof(t->name)) ||
                       smdhName(CFG_LANGUAGE_JP, t->name, sizeof(t->name))))
            ssFormatTid(t->id, t->name);
        t->save = checkSave(t->id);
        if (t->save == SAVE_YES) t->saved = plSaveTime(t->id);
        g_count++;
    }
    free(ids);
    if (g_closing) return;
    datesFromHistory();
    gamesSort();
}

void gamesSort(void)
{
    if (g_count) qsort(g_titles, g_count, sizeof(Title), cmpTitle);
    for (g_official = 0; g_official < g_count && ssIsOfficial(g_titles[g_official].id); g_official++) {}
}

Title *gamesFind(u64 tid)
{
    for (u32 i = 0; i < g_count; i++) if (g_titles[i].id == tid) return &g_titles[i];
    return NULL;
}

static struct { Thread t; volatile bool done; bool ok; u64 tid; u16 px[48 * 48]; } s_look; // gamesNextIcon

void gamesFree(void)
{
    gamesWait();
    if (s_look.t) { threadJoin(s_look.t, U64_MAX); threadFree(s_look.t); s_look.t = NULL; }
    for (u32 i = 0; i < g_count; i++) if (g_titles[i].icon) C3D_TexDelete(&g_titles[i].tex);
    free(g_titles);
    g_titles = NULL;
    g_count = 0;
}

void gamesDrawIcon(const Title *t, float x, float y, float size, bool faded)
{
    if (!t->icon) {
        uiRect(x, y, size, size, COL_SOFT);
        uiIcon(I_GAME, x + size / 4, y + size / 4, size / 2, COL_DIM);
        return;
    }
    C2D_ImageTint tint;
    C2D_PlainImageTint(&tint, COL_CARD, 0.55f);
    C2D_DrawImageAt((C2D_Image){(C3D_Tex *)&t->tex, &s_sub}, x, y, 0.5f, faded ? &tint : NULL, size / 48, size / 48);
}

// ---- Files on the SD card ----

bool writeAtomic(const char *path, const void *data, size_t len)
{
    char tmp[96];
    snprintf(tmp, sizeof(tmp), "%s.new", path);
    FILE *f = fopen(tmp, "wb");
    if (!f) return false;
    bool ok = fwrite(data, 1, len, f) == len;
    ok = fclose(f) == 0 && ok;
    if (ok) { remove(path); ok = rename(tmp, path) == 0; }
    if (!ok) remove(tmp);
    return ok;
}

bool gamesLoadSelection(void)
{
    static char buf[SS_GAMES_MAX_BYTES];
    g_sel.count = 0;
    FILE *f = fopen(SD(SS_GAMES_FILE), "rb");
    if (!f) return true; // first time
    size_t n = fread(buf, 1, sizeof(buf), f);
    bool ok = !ferror(f);
    fclose(f);
    ssListParse(&g_sel, buf, n);
    return ok;
}

bool gamesSaveSelection(void)
{
    static char buf[SS_GAMES_MAX_BYTES];
    size_t n = ssListFormat(&g_sel, buf, sizeof(buf));
    return writeAtomic(SD(SS_GAMES_FILE), buf, n);
}

static int s_all = -1; // remembered: the settings ask on every frame, and the SD card is slow
bool gamesAllOfficial(void) { return s_all >= 0 ? s_all : (s_all = access(SD(SS_ALL_FILE), F_OK) == 0); }
bool gamesNotAll(void) { s_all = -1; return remove(SD(SS_ALL_FILE)) == 0; }

int gamesDropOfficial(void)
{
    u32 left = 0;
    if (!gamesLoadSelection()) return -1;
    for (u32 i = 0; i < g_count; i++) {
        const Title *t = &g_titles[i];
        if (!gamesChosen(t)) continue;
        if (!t->installed || !ssIsOfficial(t->id) || t->st.base || t->st.remote || t->cloud.version) left++;
        else ssListRemove(&g_sel, t->id);
    }
    if (!gamesSaveSelection()) { gamesLoadSelection(); return -1; }
    gamesNotAll();
    remove(SD(SS_FIRST_FILE));
    return (int)left;
}

u32 gamesOfficialHere(void)
{
    u32 n = 0;
    for (u32 i = 0; i < g_count; i++) n += g_titles[i].installed && ssIsOfficial(g_titles[i].id);
    return n;
}

int gamesSelectOfficial(bool start)
{
    static char buf[SS_GAMES_MAX_BYTES];
    static SsGameList seen;
    int added = 0;
    seen.count = 0;
    if (!start) {
        FILE *f = fopen(SD(SS_ALL_FILE), "rb");
        if (!f) return 0;
        size_t n = fread(buf, 1, sizeof(buf), f);
        bool ok = !ferror(f);
        fclose(f);
        if (!ok) return -1;
        ssListParse(&seen, buf, n);
    }
    u32 before = seen.count;
    if (!gamesLoadSelection()) return -1; // the module may have changed it
    for (u32 i = 0; i < g_count; i++) {
        const Title *t = &g_titles[i];
        if (!t->installed || !ssIsOfficial(t->id) || ssListContains(&seen, t->id)) continue;
        if (gamesChosen(t)) { ssListAdd(&seen, t->id); continue; }
        if (!ssListAdd(&g_sel, t->id)) continue; // full: maybe another day
        ssListAdd(&seen, t->id);
        added++;
    }
    if (!start && seen.count == before) return 0;
    if (added && !gamesSaveSelection()) { gamesLoadSelection(); return -1; }
    if (start && added) writeAtomic(SD(SS_FIRST_FILE), "1", 1);
    s_all = -1;
    return writeAtomic(SD(SS_ALL_FILE), buf, ssListFormat(&seen, buf, sizeof(buf))) ? added : -1;
}

bool gamesToggle(Title *t, const char **error)
{
    *error = T("No se pudo leer la lista de juegos de la SD.");
    if (!gamesLoadSelection()) return false; // the module may have changed it
    bool was = gamesChosen(t);
    *error = T("Ya hay 256 juegos marcados, que es el máximo.");
    if (was) ssListRemove(&g_sel, t->id);
    else if (!ssListAdd(&g_sel, t->id)) return false;
    if (gamesSaveSelection()) return true;
    if (was) ssListAdd(&g_sel, t->id); else ssListRemove(&g_sel, t->id);
    *error = T("No se pudo guardar la lista en la SD.");
    return false;
}

static void readState(u64 tid, SsGameState *st)
{
    char path[80], buf[256];
    memset(st, 0, sizeof(*st));
    st->status = ST_NONE;
    ssGamePath(path, sizeof(path), SD(SS_STATE_DIR), tid, ".txt");
    FILE *f = fopen(path, "rb");
    if (!f) return;
    size_t n = fread(buf, 1, sizeof(buf), f);
    fclose(f);
    ssStateParse(st, g_paired ? g_cfg.acct : "", buf, n);
}

void gamesLoadState(Title *t)
{
    if (gamesChosen(t)) readState(t->id, &t->st);
    else { memset(&t->st, 0, sizeof(t->st)); t->st.status = ST_NONE; }
}

// One file per game: many, for the thread that draws.
static struct { u64 tid; SsGameState st; } s_read[SS_MAX_GAMES];
static u32 s_readCount;
void gamesReadStates(void)
{
    s_readCount = 0;
    for (u32 i = 0; i < g_sel.count && i < SS_MAX_GAMES; i++) {
        s_read[i].tid = g_sel.ids[i];
        readState(s_read[i].tid, &s_read[i].st);
        s_readCount = i + 1;
    }
}

void gamesUseStates(void)
{
    for (u32 i = 0; i < g_count; i++) {
        Title *t = &g_titles[i];
        u32 k = 0;
        while (k < s_readCount && s_read[k].tid != t->id) k++;
        if (k < s_readCount && gamesChosen(t)) t->st = s_read[k].st;
        else gamesLoadState(t); // marked in the meantime
    }
    s_readCount = 0;
}

void gamesLoadStates(void)
{
    for (u32 i = 0; i < g_count && !g_closing; i++) gamesLoadState(&g_titles[i]);
}

void configLoad(void)
{
    char buf[400];
    FILE *f = fopen(SD(SS_CONFIG_FILE), "rb");
    size_t n = f ? fread(buf, 1, sizeof(buf), f) : 0;
    if (f) fclose(f);
    g_paired = ssConfigParse(&g_cfg, buf, n);
}

bool configSave(const SsConfig *c)
{
    char buf[400];
    size_t n = ssConfigFormat(c, buf, sizeof(buf));
    return n && writeAtomic(SD(SS_CONFIG_FILE), buf, n);
}

// ---- The account ----

char *gamesLibrary(void)
{
    char *out = malloc(g_count * 200 + 1), *o = out;
    if (!out) return NULL;
    *o = '\0';
    for (u32 i = 0; i < g_count; i++) {
        const Title *t = &g_titles[i];
        char tid[17], hex[165];
        size_t n = strlen(t->name);
        if (!t->installed || n == 0) continue;
        if (n > 80) n = 80;
        ssFormatTid(t->id, tid);
        toHex((const uint8_t *)t->name, n, hex);
        o += sprintf(o, "%s %d %s\n", tid, t->save != SAVE_NO, hex);
    }
    return out;
}

static Title *addTitle(u64 tid)
{
    if (g_count == s_cap) {
        Title *n = realloc(g_titles, (s_cap + 64) * sizeof(Title));
        if (!n) return NULL;
        g_titles = n;
        s_cap += 64;
    }
    Title *t = &g_titles[g_count++];
    memset(t, 0, sizeof(*t));
    t->id = tid;
    t->st.status = ST_NONE;
    t->cloud.design = -1;
    ssFormatTid(tid, t->name);
    return t;
}

static bool readCachedIcon(u64 tid, u16 *px)
{
    char path[80];
    ssGamePath(path, sizeof(path), SD(SS_ICON_DIR), tid, ".bin");
    FILE *f = fopen(path, "rb");
    bool ok = f && fread(px, 1, ICON_BYTES, f) == ICON_BYTES;
    if (f) fclose(f);
    return ok;
}

static void loadCachedIcon(Title *t)
{
    static u16 px[48 * 48];
    if (readCachedIcon(t->id, px)) loadIcon(t, px, true);
}

// Ours that the cloud doesn't have, or others' that are not here yet.
bool gamesIconsMissing(void)
{
    for (u32 i = 0; i < g_count; i++) {
        const Title *t = &g_titles[i];
        if (!t->cloud.known) continue;
        bool open = iconPublic(&g_cfg, t->id);
        if (t->installed ? t->icon && !t->cloud.icon && (!open || iconCheckDue()) : !t->icon && (t->cloud.icon || open)) return true;
    }
    return false;
}

static Title *nextIcon(void)
{
    for (u32 i = 0; i < g_count && !g_closing; i++) {
        Title *t = &g_titles[i];
        if (t->icon || t->installed || t->looked) continue;
        t->looked = true;
        return t;
    }
    return NULL;
}
void gamesLoadIcons(void) { for (Title *t; (t = nextIcon());) loadCachedIcon(t); }

// With the list on the screen, they are read one at a time in another thread.
static void lookThread(void *arg)
{
    (void)arg;
    s_look.ok = readCachedIcon(s_look.tid, s_look.px);
    s_look.done = true;
}
bool gamesNextIcon(void)
{
    if (s_look.t) {
        if (!s_look.done) return true;
        threadJoin(s_look.t, U64_MAX);
        threadFree(s_look.t);
        s_look.t = NULL;
        Title *t = gamesFind(s_look.tid);
        if (s_look.ok && t && !t->icon && !t->installed) loadIcon(t, s_look.px, true);
    }
    Title *t = nextIcon();
    s32 prio = 0x30;
    if (!t) return false;
    s_look.tid = t->id;
    s_look.done = false;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    s_look.t = threadCreate(lookThread, NULL, 0x4000, prio + 1, -2, false);
    if (!s_look.t) loadCachedIcon(t);
    return true;
}

void gamesIconHere(u64 tid)
{
    Title *t = gamesFind(tid);
    if (t && !t->icon && !t->installed) loadCachedIcon(t);
}

static bool hexText(const char **p, const char *end, char *out, size_t cap)
{
    char w[170];
    out[0] = '\0';
    if (!ssWord(p, end, w, sizeof(w)) || strlen(w) / 2 >= cap) return false;
    if (strcmp(w, "-") == 0) return true;
    size_t n = strlen(w) / 2;
    if (strlen(w) % 2 || !fromHex(w, (uint8_t *)out, n)) return false;
    out[n] = '\0';
    return true;
}

static bool mergeGame(const char *p, const char *end)
{
    char w[40], name[90];
    u32 sel, icon, size;
    u64 tid;
    Cloud c = {.known = true};
    if (!ssWord(&p, end, w, sizeof(w)) || !ssParseTid(w, strlen(w), &tid) || !ssNumber(&p, end, &sel) || !ssNumber(&p, end, &icon) ||
        !ssNumber(&p, end, &c.version) || !ssNumber(&p, end, &c.created) || !ssNumber(&p, end, &c.saved) || !ssNumber(&p, end, &size) ||
        !ssWord(&p, end, c.dev, sizeof(c.dev)) || !ssDeviceName(&p, end, c.device) || !ssWord(&p, end, w, sizeof(w))) return false;
    c.design = uiDesign(w);
    c.selected = sel;
    c.icon = icon;
    char where[100];
    if (!ssWord(&p, end, where, sizeof(where)) || !hexText(&p, end, name, sizeof(name))) return false;
    for (const char *q = where; *q >= '0' && *q <= '9';) {
        u32 i = strtoul(q, (char **)&q, 10);
        if (i < MAX_DEVICES) c.where |= BIT(i);
        if (*q == ',') q++;
    }
    if (!ssIsGameTitle(tid)) return true;
    Title *t = gamesFind(tid);
    if (!t && !(t = addTitle(tid))) return false;
    t->cloud = c;
    if (!t->installed && name[0]) snprintf(t->name, sizeof(t->name), "%s", name);
    return true;
}

bool gamesMerge(const char *text, size_t len)
{
    const char *p = text, *end = text + len;
    bool ok = false;
    g_deviceCount = 0;
    g_me = -1;
    for (u32 i = 0; i < g_count; i++) { memset(&g_titles[i].cloud, 0, sizeof(Cloud)); g_titles[i].cloud.design = -1; }
    while (p < end && !ok) {
        const char *nl = memchr(p, '\n', end - p), *q = p + 2;
        char w[40];
        if (!nl) break;
        if (nl - p == 3 && memcmp(p, "end", 3) == 0) ok = true;
        else if (*p == 'd' && g_deviceCount < MAX_DEVICES) {
            Device *d = &g_devices[g_deviceCount];
            if (!ssWord(&q, nl, d->id, sizeof(d->id)) || !ssDeviceName(&q, nl, d->name) || !ssWord(&q, nl, w, sizeof(w)) ||
                !ssNumber(&q, nl, &d->seen)) break;
            d->design = uiDesign(w);
            if (!ssWord(&q, nl, d->hw, sizeof(d->hw))) d->hw[0] = '\0'; // older server
            if (strcmp(d->id, g_cfg.device) == 0) g_me = (int)g_deviceCount;
            g_deviceCount++;
        } else if (*p == 'g' && !mergeGame(q, nl)) break;
        p = nl + 1;
    }
    // Drop the ones that were only on other consoles and are now on none.
    for (u32 i = 0; i < g_count;) {
        Title *t = &g_titles[i];
        if (t->installed || t->cloud.known || gamesChosen(t)) {
            i++;
            continue;
        }
        if (t->icon) C3D_TexDelete(&t->tex);
        *t = g_titles[--g_count];
    }
    gamesSort();
    return ok;
}

void gamesForgetCloud(void) { gamesMerge("end\n", 4); }

void gamesLoadCloudFile(void)
{
    FILE *f = fopen(SD(SS_CLOUD_FILE), "rb");
    if (!f) return;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    rewind(f);
    char *b = n > 0 ? malloc(n) : NULL;
    if (b && fread(b, 1, n, f) == (size_t)n) gamesMerge(b, n);
    free(b);
    fclose(f);
}

u32 gamesOf(int device)
{
    u32 n = 0;
    for (u32 i = 0; i < g_count; i++) {
        const Cloud *c = &g_titles[i].cloud;
        n += c->version && ((c->where & BIT(device)) || strcmp(c->dev, g_devices[device].id) == 0);
    }
    return n;
}

u8 gamesNewest(const Title *t)
{
    // The game has only just created the local one: even if it is from today, it is worth nothing.
    if (t->st.status == ST_FRESH) return KEEP_CLOUD;
    // The cloud one was saved some time between `saved` and `created`. If that isn't enough to be
    // sure, better to say nothing than to recommend the old one.
    if (t->saved && t->saved > t->cloud.created) return KEEP_LOCAL;
    if (t->played && t->saved <= t->cloud.saved) return KEEP_CLOUD;
    return KEEP_NONE;
}

// ---- News ----
//
// seen.txt: "t <time>", "g <TID> <version>" and "d <console>", one per line.

static void addNews(u64 tid, int device)
{
    if (g_newsCount < sizeof(g_news) / sizeof(*g_news)) g_news[g_newsCount++] = (News){tid, device};
}

// Writing takes the SD card a while, and this happens with the list of games already on the screen.
static Thread s_writer;
static struct { char *data; size_t len; } s_seen;
static void writeSeen(void *arg)
{
    (void)arg;
    writeAtomic(SD(SS_SEEN_FILE), s_seen.data, s_seen.len);
    free(s_seen.data);
}
void gamesWait(void)
{
    if (!s_writer) return;
    threadJoin(s_writer, U64_MAX);
    threadFree(s_writer);
    s_writer = NULL;
}

static void newsSave(void)
{
    s32 prio = 0x30;
    gamesWait();
    char *b = malloc(g_count * 40 + g_deviceCount * 24 + 40), *o = b, tid[17];
    if (!b) return;
    o += sprintf(o, "t %lu\n", localNow());
    for (u32 i = 0; i < g_count; i++) {
        if (!g_titles[i].cloud.version) continue;
        ssFormatTid(g_titles[i].id, tid);
        o += sprintf(o, "g %s %lu\n", tid, g_titles[i].cloud.version);
    }
    for (u32 i = 0; i < g_deviceCount; i++) o += sprintf(o, "d %s\n", g_devices[i].id);
    s_seen.data = b;
    s_seen.len = o - b;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    s_writer = threadCreate(writeSeen, NULL, 0x4000, prio + 1, -2, false);
    if (!s_writer) writeSeen(NULL);
}

void newsUpdate(void)
{
    char line[64], w[20];
    bool known[MAX_DEVICES] = {false};
    u32 *seen = calloc(g_count + 1, sizeof(u32));
    FILE *f = fopen(SD(SS_SEEN_FILE), "rb");
    g_newsCount = g_newsSince = 0;
    if (!seen) { if (f) fclose(f); return; }
    while (f && fgets(line, sizeof(line), f)) {
        const char *p = line + 2, *end = line + strlen(line);
        u64 tid;
        u32 v;
        if (end - line < 3) continue;
        if (line[0] == 't') ssNumber(&p, end, &g_newsSince);
        else if (!ssWord(&p, end, w, sizeof(w))) continue;
        else if (line[0] == 'g' && ssParseTid(w, strlen(w), &tid) && ssNumber(&p, end, &v)) {
            Title *t = gamesFind(tid);
            if (t) seen[t - g_titles] = v;
        } else if (line[0] == 'd')
            for (u32 i = 0; i < g_deviceCount; i++) known[i] |= strcmp(g_devices[i].id, w) == 0;
    }
    if (f) fclose(f);
    if (g_newsSince) {
        for (u32 i = 0; i < g_count; i++) if (gamesChosen(&g_titles[i]) && ssIsConflict(g_titles[i].st.status)) addNews(g_titles[i].id, -1);
        for (u32 i = 0; i < g_count; i++) {
            const Title *t = &g_titles[i];
            if ((t->cloud.selected || gamesChosen(t)) && !ssIsConflict(t->st.status) && t->cloud.version > seen[i] &&
                strcmp(t->cloud.dev, g_cfg.device) != 0) addNews(t->id, -1);
        }
        for (u32 i = 0; i < g_deviceCount; i++) if (!known[i] && (int)i != g_me) addNews(0, (int)i);
    }
    free(seen);
    newsSave();
}
