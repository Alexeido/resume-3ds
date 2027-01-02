// The part of GitHub only the app uses: signing in, choosing a repository, and everything it
// shows (each console's games, icons, history).
#include "github.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "engine.h"
#include "sha256.h"

#define ICON_BYTES (48 * 48 * 2)
#define MAX_PINNED 50

// library.txt: "<TID> <consoles, one bit per number, in hex> <icon 0|1> <name>"
static char s_libText[192 * 1024], s_newText[192 * 1024];
static GhText s_lib = {s_libText, 0, sizeof(s_libText)}, s_new = {s_newText, 0, sizeof(s_newText)};
typedef struct { char tid[17], name[250]; uint32_t where, icon; } LibGame;

static const char *endOf(const char *p) { const char *nl = strchr(p, '\n'); return nl ? nl : p + strlen(p); }

static bool libParse(const char *p, LibGame *g)
{
    char w[12];
    const char *end = endOf(p);
    if (!ssWord(&p, end, g->tid, sizeof(g->tid)) || strlen(g->tid) != 16 || !ssWord(&p, end, w, sizeof(w))) return false;
    g->where = (uint32_t)strtoul(w, NULL, 16);
    return ssNumber(&p, end, &g->icon) && ssWord(&p, end, g->name, sizeof(g->name));
}

static bool libAdd(GhText *t, const LibGame *g)
{
    static char line[300];
    int n = snprintf(line, sizeof(line), "%s %lx %lu %s\n", g->tid, (unsigned long)g->where, (unsigned long)g->icon, g->name);
    return n > 0 && n < (int)sizeof(line) && ghCollect(t, line, (uint32_t)n);
}

static SsResult loadLibrary(void)
{
    int status;
    s_lib.len = 0;
    s_lib.text[0] = '\0';
    SsResult r = ghGet("library.txt", ghCollect, &s_lib, s_lib.cap, &status);
    if (r == SS_ERR_IO) return SS_ERR_PROTO;
    return r != SS_OK || status == 200 || status == 404 ? r : ghFailed(status);
}

static void say(GhPlan *p, const char *what, const SsConfig *cfg)
{
    GhDevice me;
    char name[80] = "";
    if (ghDevice(cfg->device, &me)) ghPlain(me.name, name, sizeof(name));
    snprintf(p->message, sizeof(p->message), "%.80s, from %.80s", what, name[0] ? name : "the app");
}

typedef struct { const SsConfig *cfg; const SsReq *q; uint64_t tid; uint32_t version, parent, on; } Ctx;

// ---- /v1/library: "TITLEID 0|1 name_in_hex" per line ----

static void useLibrary(GhPlan *p)
{
    GhChange *c = ghChange(p, "library.txt");
    c->data = s_new.text;
    c->len = s_new.len;
}

static void planLibrary(void *ctx, GhPlan *p)
{
    static LibGame g;
    static char hex[260];
    const Ctx *x = ctx;
    const char *text = x->q->text, *end = text + x->q->len;
    GhDevice me;
    if (!ghDevice(x->cfg->device, &me)) { p->result = SS_ERR_AUTH; return; }
    p->result = loadLibrary();
    if (p->result != SS_OK) return;
    uint32_t bit = 1u << me.slot;
    bool ok = true, dirty = false;
    s_new.len = 0;
    for (const char *l = NULL; ok && (l = ghNext(&s_lib, l));) {
        if (!libParse(l, &g)) continue;
        uint32_t was = g.where;
        g.where = strstr(text, g.tid) ? g.where | bit : g.where & ~bit;
        dirty |= g.where != was;
        ok = libAdd(&s_new, &g);
    }
    for (const char *s = text; ok && s < end; s = endOf(s) + 1) {
        const char *w = s, *nl = endOf(s);
        uint64_t tid;
        uint32_t has;
        if (!ssWord(&w, nl, g.tid, sizeof(g.tid)) || !ssParseTid(g.tid, strlen(g.tid), &tid) || !ssNumber(&w, nl, &has) ||
            !ssWord(&w, nl, hex, sizeof(hex)) || !ghFromHex(hex, g.name, sizeof(g.name))) { p->status = 400; return; }
        if (s_lib.len && strstr(s_lib.text, g.tid)) continue;
        g.where = bit;
        g.icon = 0;
        dirty = true;
        ok = libAdd(&s_new, &g);
    }
    if (!ok) { p->status = 413; return; }
    if (!dirty) return;
    useLibrary(p);
    say(p, "List of installed games", x->cfg);
}

// ---- /v1/icons: Title ID (8 bytes) + icon ----

static void planIcons(void *ctx, GhPlan *p)
{
    static LibGame g;
    const Ctx *x = ctx;
    const uint8_t *data = (const uint8_t *)x->q->text;
    p->result = loadLibrary();
    if (p->result != SS_OK) return;
    if (x->q->len == 0 || x->q->len % (8 + ICON_BYTES) || x->q->len / (8 + ICON_BYTES) >= GH_CHANGES) { p->status = 400; return; }
    s_new.len = 0;
    for (const char *l = NULL; (l = ghNext(&s_lib, l));) {
        if (!libParse(l, &g)) continue;
        for (uint32_t i = 0; !g.icon && i < x->q->len; i += 8 + ICON_BYTES) {
            uint64_t tid;
            char t[17];
            memcpy(&tid, data + i, 8);
            ssFormatTid(tid, t);
            if (strcmp(t, g.tid) != 0) continue;
            g.icon = 1;
            GhChange *c = ghChange(p, "icons/%s.bin", t);
            c->data = data + i + 8;
            c->len = ICON_BYTES;
        }
        if (!libAdd(&s_new, &g)) { p->status = 413; return; }
    }
    if (!p->count) return;
    useLibrary(p);
    say(p, "Icons", x->cfg);
}

#define ICONS_MAX 32
typedef struct { uint32_t count; int now; uint64_t tid[ICONS_MAX]; char sha[ICONS_MAX][41]; } Wanted;

static void onIcon(GhJson *j, const char *key, const char *value)
{
    Wanted *w = j->ctx;
    uint64_t tid;
    if (j->depth != 2) return;
    if (strcmp(key, "name") == 0) { // it comes before "sha"
        w->now = -1;
        if (strlen(value) != 20 || strcmp(value + 16, ".bin") != 0 || !ssParseTid(value, 16, &tid)) return;
        for (uint32_t i = 0; i < w->count; i++) if (w->tid[i] == tid) w->now = (int)i;
    } else if (strcmp(key, "sha") == 0 && w->now >= 0 && strlen(value) == 40) strcpy(w->sha[w->now], value);
}

static SsResult getIcons(const SsReq *q, int *status)
{
    static char data[ICON_BYTES + 1];
    static Wanted w;
    const char *p = q->text, *end = q->text + q->len;
    char t[20];
    memset(&w, 0, sizeof(w));
    w.now = -1;
    while (w.count < ICONS_MAX && ssWord(&p, end, t, sizeof(t)))
        if (!ssParseTid(t, strlen(t), &w.tid[w.count++])) { *status = 400; return SS_OK; }
    SsResult r = ghLoad(false);
    if (r == SS_OK) r = ghDir("icons", onIcon, &w, status);
    for (uint32_t i = 0; r == SS_OK && i < w.count; i++) {
        GhText one = {data, 0, sizeof(data)};
        if (strspn(w.sha[i], "0123456789abcdef") != 40) continue;
        r = ghBlob(w.sha[i], ghCollect, &one, ICON_BYTES, status);
        if (r == SS_OK && *status == 200 && one.len == ICON_BYTES && (!q->sink(q->ctx, &w.tid[i], 8) || !q->sink(q->ctx, data, ICON_BYTES))) return SS_ERR_IO;
    }
    *status = 200;
    return r;
}

// ---- /v1/overview ----

// Dates are stored in UTC. The app gets them in the console's time: what its clock says
// minus GitHub's time, whatever it is set to. If it is about a time zone, exactly that.
static uint32_t localTime(uint32_t t)
{
    int32_t off = (int32_t)(plNow() - g_ghDate), zone = (off + (off < 0 ? -450 : 450)) / 900 * 900;
    if (off - zone < 120 && zone - off < 120) off = zone;
    return t ? t + (uint32_t)off : 0;
}

static bool say2(const SsReq *q, const char *s) { return q->sink(q->ctx, s, (uint32_t)strlen(s)); }

// The console's current picture; if the console is gone, the one it had back then.
static const char *designOf(const char *dev, const char *then)
{
    static GhDevice d;
    return ghDevice(dev, &d) && strcmp(d.design, "-") != 0 ? d.design : then;
}

static bool overviewGame(const SsReq *q, const GhGame *g, const LibGame *l)
{
    static char line[900], dev[170], name[260];
    char where[100] = "", t[17];
    size_t n = 0;
    uint32_t i = 0;
    GhDevice d;
    for (const char *p = NULL; l && (p = ghNext(&g_ghIndex, p));) {
        if (!ghDeviceParse(p, &d)) continue;
        if (l->where >> d.slot & 1 && n < sizeof(where) - 5) n += (size_t)sprintf(where + n, "%s%lu", n ? "," : "", (unsigned long)i);
        i++;
    }
    if (!g->selected && !g->version && !where[0]) return true;
    ssFormatTid(g->tid, t);
    ghToHex(g->devName, dev, sizeof(dev));
    ghToHex(l && strcmp(g->name, "-") == 0 ? l->name : g->name, name, sizeof(name));
    if (strlen(name) > 160) name[160] = '\0'; // 80 bytes, same as the server
    snprintf(line, sizeof(line), "g %s %lu %lu %lu %lu %lu %lu %s %s %s %s %s\n", t, (unsigned long)g->selected, (unsigned long)(l ? l->icon : 0),
             (unsigned long)g->version, (unsigned long)localTime(g->created), (unsigned long)localTime(g->saved), (unsigned long)g->size, g->dev, dev,
             designOf(g->dev, g->design), where[0] ? where : "-", name);
    return say2(q, line);
}

static SsResult overview(const SsReq *q, int *status)
{
    static GhGame g;
    static LibGame l;
    char line[256], name[170];
    GhDevice d;
    SsResult r = ghLoad(false);
    if (r == SS_OK) r = loadLibrary();
    if (r != SS_OK) return r;
    snprintf(line, sizeof(line), "t %lu\n", (unsigned long)localTime(g_ghDate));
    bool ok = say2(q, line);
    for (const char *p = NULL; ok && (p = ghNext(&g_ghIndex, p));) {
        if (!ghDeviceParse(p, &d)) continue;
        ghToHex(d.name, name, sizeof(name));
        snprintf(line, sizeof(line), "d %s %s %s %lu %s\n", d.id, name, d.design, (unsigned long)localTime(d.seen), d.hw[0] ? d.hw : "-");
        ok = say2(q, line);
    }
    for (const char *p = NULL; ok && (p = ghNext(&s_lib, p));) {
        uint64_t tid;
        if (!libParse(p, &l) || !ssParseTid(l.tid, 16, &tid)) continue;
        ghFind(tid, &g);
        ok = overviewGame(q, &g, &l);
    }
    for (const char *p = NULL; ok && (p = ghNext(&g_ghIndex, p));) {
        char t[17];
        if (!ghGameParse(p, &g)) continue;
        ssFormatTid(g.tid, t);
        if (!strstr(s_lib.text, t)) ok = overviewGame(q, &g, NULL);
    }
    *status = 200;
    return ok && say2(q, "end\n") ? SS_OK : SS_ERR_IO;
}

// ---- History ----

static SsResult history(const SsReq *q, uint64_t tid, int *status)
{
    static GhGame g;
    static GhVersion v;
    char line[320], dev[170];
    SsResult r = ghLoad(false);
    if (r != SS_OK) return r;
    ghFind(tid, &g);
    r = ghLoadHistory(tid, g.version);
    if (r != SS_OK) return r;
    bool ok = true;
    for (const char *p = NULL; ok && (p = ghNext(&g_ghHist, p));) {
        if (!ghVersionParse(p, &v)) continue;
        ghToHex(v.devName, dev, sizeof(dev));
        snprintf(line, sizeof(line), "%lu %lu %lu %lu %s %s %lu\n", (unsigned long)v.version, (unsigned long)localTime(v.created), (unsigned long)v.size,
                 (unsigned long)v.pinned, dev, designOf(v.dev, v.design), (unsigned long)localTime(v.saved));
        ok = say2(q, line);
    }
    *status = 200;
    return ok && say2(q, "end\n") ? SS_OK : SS_ERR_IO;
}

static bool findVersion(uint32_t version, GhVersion *v)
{
    for (const char *l = NULL; (l = ghNext(&g_ghHist, l));) if (ghVersionParse(l, v) && v->version == version) return true;
    return false;
}

static void messageFor(GhPlan *p, const GhGame *g, const char *fmt, uint32_t version, const SsConfig *cfg)
{
    static char name[250], text[200];
    ghPlain(g->name, name, sizeof(name));
    int n = snprintf(text, sizeof(text), "%.50s: ", name[0] ? name : "A game");
    snprintf(text + n, sizeof(text) - (size_t)n, fmt, (unsigned long)version);
    say(p, text, cfg);
}

// Going back to a version: it is a new one using the same package. Nothing is deleted.
static void planRestore(void *ctx, GhPlan *p)
{
    static GhGame g;
    static GhVersion v;
    const Ctx *x = ctx;
    GhDevice me;
    ghFind(x->tid, &g);
    p->result = ghLoadHistory(x->tid, g.version);
    if (p->result != SS_OK) return;
    if (!findVersion(x->version, &v)) { p->status = 404; return; }
    if (p->tries && g.version == x->parent + 1 && g.file == v.file && strcmp(g.dev, x->cfg->device) == 0) return; // it had already arrived
    if (g.version != x->parent) { p->status = 409; return; }
    if (x->version == g.version) { p->status = 400; return; }
    if (!ghDevice(x->cfg->device, &me)) { p->result = SS_ERR_AUTH; return; }
    v.version = g.version + 1;
    v.created = g_ghDate;
    v.pinned = 0;
    strcpy(v.dev, me.id);
    snprintf(v.devName, sizeof(v.devName), "%.60s+(v%lu)", me.name, (unsigned long)x->version);
    strcpy(v.design, me.design);
    if (!ghAddVersion(p, &g, &v)) { p->status = 413; return; }
    messageFor(p, &g, "back to save %lu", x->version, x->cfg);
}

static void planPin(void *ctx, GhPlan *p)
{
    static GhGame g;
    static GhVersion v;
    const Ctx *x = ctx;
    uint32_t pinned = 0;
    char t[17];
    ghFind(x->tid, &g);
    p->result = ghLoadHistory(x->tid, g.version);
    if (p->result != SS_OK) return;
    for (const char *l = NULL; (l = ghNext(&g_ghHist, l));) if (ghVersionParse(l, &v)) pinned += v.pinned;
    if (!findVersion(x->version, &v)) { p->status = 404; return; }
    if (v.pinned == x->on) return;
    if (x->on && pinned >= MAX_PINNED) { p->status = 409; return; }
    v.pinned = x->on;
    if (!ghPutVersion(&v)) { p->status = 413; return; }
    ssFormatTid(x->tid, t);
    GhChange *c = ghChange(p, "history/%s.txt", t);
    c->data = g_ghHist.text;
    c->len = g_ghHist.len;
    messageFor(p, &g, x->on ? "save %lu pinned" : "save %lu unpinned", x->version, x->cfg);
}

// ---- /v1/me: "name_in_hex picture" ----

static void planMe(void *ctx, GhPlan *p)
{
    const Ctx *x = ctx;
    const char *s = x->q->text, *end = s + x->q->len;
    char hex[100], name[80], design[32];
    GhDevice me;
    if (!ghDevice(x->cfg->device, &me)) { p->result = SS_ERR_AUTH; return; }
    if (!ssWord(&s, end, hex, sizeof(hex)) || !ghFromHex(hex, name, sizeof(name)) || !ssWord(&s, end, design, sizeof(design)) ||
        strspn(design, "abcdefghijklmnopqrstuvwxyz0123456789-") != strlen(design) || strcmp(name, "-") == 0) { p->status = 400; return; }
    if (strcmp(me.name, name) == 0 && strcmp(me.design, design) == 0) return;
    strcpy(me.name, name);
    strcpy(me.design, design);
    if (!ghPutDevice(&me) || !ghChangeIndex(p)) { p->status = 413; return; }
    say(p, "Name and picture of the console", x->cfg);
}

// ---- /v1/hw: a fingerprint of the hardware, to recognise the console if it ever comes back empty ----

static bool isId(const char *s) { return strlen(s) == 16 && strspn(s, "0123456789abcdef") == 16; }

static void planHw(void *ctx, GhPlan *p)
{
    const Ctx *x = ctx;
    GhDevice me;
    if (!ghDevice(x->cfg->device, &me)) { p->result = SS_ERR_AUTH; return; }
    if (!isId(x->q->text)) { p->status = 400; return; }
    if (strcmp(me.hw, x->q->text) == 0) return;
    strcpy(me.hw, x->q->text);
    if (!ghPutDevice(&me) || !ghChangeIndex(p)) { p->status = 413; return; }
    say(p, "Fingerprint of the console", x->cfg);
}

// Its number will go to another console some day, which must not inherit its games.
static bool leaveLibrary(GhPlan *p, uint32_t slot)
{
    static LibGame g;
    bool ok = true, dirty = false;
    s_new.len = 0;
    for (const char *l = NULL; ok && (l = ghNext(&s_lib, l));) {
        if (!libParse(l, &g)) continue;
        dirty |= g.where >> slot & 1;
        g.where &= ~(1u << slot);
        ok = libAdd(&s_new, &g);
    }
    if (ok && dirty) useLibrary(p);
    return ok;
}

// ---- /v1/remove: a console or computer of the account, by its id. It may be this one ----

static void planRemove(void *ctx, GhPlan *p)
{
    const Ctx *x = ctx;
    GhDevice d;
    char name[80];
    bool mine = strcmp(x->q->text, x->cfg->device) == 0;
    if (!mine && !ghDevice(x->cfg->device, &d)) { p->result = SS_ERR_AUTH; return; }
    if (!isId(x->q->text)) { p->status = 400; return; }
    if (!ghDevice(x->q->text, &d)) return; // already done
    p->result = loadLibrary();
    if (p->result != SS_OK) return;
    bool ok = leaveLibrary(p, d.slot);
    ghDropDevice(d.slot);
    if (!ok || (!mine && !ghMarkRemoved(d.id)) || !ghChangeIndex(p)) { p->status = 413; return; }
    ghPlain(d.name, name, sizeof(name));
    snprintf(p->message, sizeof(p->message), "Removed from the account: %.80s", name);
}

// ---- /v1/adopt: this console is one that was already in the account. It takes over its name and
// picture, and the old entry is gone, so whoever was using it can't save any more. ----

typedef struct { const SsConfig *cfg; const char *id; char name[80]; } AdoptCtx;

static void planAdopt(void *ctx, GhPlan *p)
{
    AdoptCtx *x = ctx;
    GhDevice me, old;
    char name[80];
    if (!ghDevice(x->cfg->device, &me)) { p->result = SS_ERR_AUTH; return; }
    if (!isId(x->id) || strcmp(x->id, me.id) == 0) { p->status = 400; return; }
    if (!ghDevice(x->id, &old)) {
        if (!p->tries || strcmp(me.name, x->name) != 0) p->status = 409; // otherwise it had already arrived
        return;
    }
    strcpy(x->name, old.name);
    p->result = loadLibrary();
    if (p->result != SS_OK) return;
    bool ok = leaveLibrary(p, old.slot);
    strcpy(me.name, old.name);
    strcpy(me.design, old.design);
    ghDropDevice(old.slot);
    if (!ok || !ghPutDevice(&me) || !ghChangeIndex(p)) { p->status = 413; return; }
    ghPlain(me.name, name, sizeof(name));
    snprintf(p->message, sizeof(p->message), "Console recovered: %.80s", name);
}

static SsResult whoami(const SsConfig *cfg, const SsReq *q, int *status)
{
    char user[48], hex[100], name[170], line[300];
    GhDevice me;
    SsResult r = ghLoad(false);
    if (r != SS_OK) return r;
    if (!ghDevice(cfg->device, &me)) return SS_ERR_AUTH;
    snprintf(user, sizeof(user), "%.*s", (int)strcspn(cfg->repo, "/") < 23 ? (int)strcspn(cfg->repo, "/") : 23, cfg->repo);
    toHex((uint8_t *)user, strlen(user), hex);
    ghToHex(me.name, name, sizeof(name));
    snprintf(line, sizeof(line), "%s %s\n", hex, name);
    *status = 200;
    return say2(q, line) ? SS_OK : SS_ERR_IO;
}

SsResult ghAppRequest(const SsConfig *cfg, const SsReq *q, int *status)
{
    Ctx x = {.cfg = cfg, .q = q};
    const char *path = q->path;
    if (strcspn(path, "?") == 12 && strncmp(path, "/v1/overview", 12) == 0) return overview(q, status);
    if (strcmp(path, "/v1/library") == 0) return ghEdit(planLibrary, &x, status);
    if (strcmp(path, "/v1/icons") == 0) return ghEdit(planIcons, &x, status);
    if (strcmp(path, "/v1/icons/get") == 0) return getIcons(q, status);
    if (strcmp(path, "/v1/me") == 0) return ghEdit(planMe, &x, status);
    if (strcmp(path, "/v1/hw") == 0) return ghEdit(planHw, &x, status);
    if (strcmp(path, "/v1/remove") == 0) return ghEdit(planRemove, &x, status);
    if (strcmp(path, "/v1/adopt") == 0) {
        AdoptCtx a = {.cfg = cfg, .id = q->text};
        return ghEdit(planAdopt, &a, status);
    }
    if (strcmp(path, "/v1/whoami") == 0) return whoami(cfg, q, status);
    if (strncmp(path, "/v1/history/", 12) == 0 && strcspn(path, "?") == 28 && ssParseTid(path + 12, 16, &x.tid)) return history(q, x.tid, status);
    bool pin = strncmp(path, "/v1/pin/", 8) == 0, back = strncmp(path, "/v1/restore/", 12) == 0;
    const char *t = path + (pin ? 8 : 12);
    if ((pin || back) && strlen(t) > 17 && ssParseTid(t, 16, &x.tid)) {
        const char *v = strchr(t, '?');
        x.version = (uint32_t)strtoul(t + 17, NULL, 10);
        if (v && pin) { x.on = strstr(v, "on=1") != NULL; return ghEdit(planPin, &x, status); }
        if (v) {
            char n[16];
            x.parent = (uint32_t)strtoul(v + 8, NULL, 10); // ?parent=
            SsResult r = ghEdit(planRestore, &x, status);
            if (r != SS_OK || *status != 200) return r;
            snprintf(n, sizeof(n), "%lu\n", (unsigned long)x.parent + 1);
            return say2(q, n) ? SS_OK : SS_ERR_IO;
        }
    }
    *status = 404;
    return SS_OK;
}

// ---- Signing in: a code is typed at github.com/login/device, on the phone or the PC ----

typedef struct { char user[16], device[64], error[32], access[720], refresh[720]; uint32_t interval, expires; } Answer;

static void onAnswer(GhJson *j, const char *key, const char *value)
{
    Answer *a = j->ctx;
#define TAKE(field, name) if (strcmp(key, name) == 0) snprintf(a->field, sizeof(a->field), "%s", value)
    TAKE(user, "user_code");
    TAKE(device, "device_code");
    TAKE(error, "error");
    TAKE(access, "access_token");
    TAKE(refresh, "refresh_token");
#undef TAKE
    if (strcmp(key, "interval") == 0) a->interval = (uint32_t)atoi(value);
    if (strcmp(key, "expires_in") == 0) a->expires = (uint32_t)atoi(value);
}

static SsResult ask(const char *path, const char *body, Answer *a)
{
    static GhJson j;
    int status;
    memset(a, 0, sizeof(*a));
    memset(&j, 0, sizeof(j));
    j.on = onAnswer;
    j.ctx = a;
    GhCall c = {.method = "POST", .path = path, .accept = "application/json", .web = true, .body = body, .len = (uint32_t)strlen(body),
                .maxReply = 8192, .sink = ghJson, .ctx = &j};
    SsResult r = ghCall(&c, &status);
    if (r != SS_OK) return r;
    if (status == 429 || status >= 500) return SS_ERR_NET;
    return status == 200 ? SS_OK : SS_ERR_SERVER;
}

SsResult ghLoginStart(const char *client, const char *scope, GhLogin *l)
{
    static Answer a;
    char body[96];
    snprintf(g_ghClient, sizeof(g_ghClient), "%s", client);
    snprintf(body, sizeof(body), "client_id=%s%s%s", g_ghClient, scope ? "&scope=" : "", scope ? scope : "");
    SsResult r = ask("/login/device/code", body, &a);
    if (r != SS_OK) return r;
    if (!a.user[0] || !a.device[0]) { plLog("GitHub no da codigo: %s", a.error); return SS_ERR_SERVER; }
    strcpy(l->user, a.user);
    strcpy(l->device, a.device);
    l->interval = a.interval >= 1 && a.interval <= 60 ? a.interval : 5;
    l->expires = a.expires ? a.expires : 900;
    return SS_OK;
}

SsResult ghLoginPoll(GhLogin *l, GhAnswer *out)
{
    static Answer a;
    char body[256];
    snprintf(body, sizeof(body), "client_id=%s&device_code=%s&grant_type=urn:ietf:params:oauth:grant-type:device_code", g_ghClient, l->device);
    SsResult r = ask("/login/oauth/access_token", body, &a);
    *out = GH_WAIT;
    if (r != SS_OK) return r;
    if (a.access[0]) {
        strcpy(g_ghAccess, a.access);
        strcpy(g_ghRefresh, a.refresh);
        memset(&a, 0, sizeof(a));
        *out = GH_YES;
    } else if (strcmp(a.error, "slow_down") == 0) l->interval = a.interval > l->interval ? a.interval : l->interval + 5;
    else if (strcmp(a.error, "expired_token") == 0 || strcmp(a.error, "token_expired") == 0) *out = GH_EXPIRED;
    else if (strcmp(a.error, "access_denied") == 0) *out = GH_DENIED;
    else if (strcmp(a.error, "authorization_pending") != 0) { plLog("GitHub no deja entrar: %s", a.error); return SS_ERR_SERVER; }
    return SS_OK;
}

// ---- Repositories ----

typedef struct { uint32_t id[8], count; } Installs;

static void onInstall(GhJson *j, const char *key, const char *value)
{
    Installs *i = j->ctx;
    if (j->depth == 3 && strcmp(key, "id") == 0 && i->count < 8) i->id[i->count++] = (uint32_t)strtoul(value, NULL, 10);
}

typedef struct { GhRepo *out, now; uint32_t cap, *count; } Repos;

static void onRepo(GhJson *j, const char *key, const char *value)
{
    Repos *r = j->ctx;
    if (j->depth != 3) return;
    if (strcmp(key, "full_name") == 0) snprintf(r->now.name, sizeof(r->now.name), "%.140s", value);
    if (strcmp(key, "private") == 0) r->now.closed = strcmp(value, "true") == 0;
    if (strcmp(key, "default_branch") == 0) snprintf(r->now.branch, sizeof(r->now.branch), "%.63s", value);
    if (!r->now.name[0] || !r->now.branch[0] || *r->count == r->cap) return;
    // "private" comes before "default_branch": by now it is already known.
    r->out[(*r->count)++] = r->now;
    memset(&r->now, 0, sizeof(r->now));
}

static SsResult list(const char *path, void (*on)(GhJson *, const char *, const char *), void *ctx)
{
    static GhJson j;
    int status;
    memset(&j, 0, sizeof(j));
    j.on = on;
    j.ctx = ctx;
    GhCall c = {.method = "GET", .path = path, .accept = "application/vnd.github+json", .maxReply = 2u << 20, .sink = ghJson, .ctx = &j};
    SsResult r = ghCall(&c, &status);
    return r != SS_OK || status == 200 ? r : ghFailed(status);
}

SsResult ghRepos(GhRepo *out, uint32_t cap, uint32_t *count)
{
    Installs in = {{0}, 0};
    static Repos to;
    char path[80];
    *count = 0;
    SsResult r = list("/user/installations?per_page=8", onInstall, &in);
    for (uint32_t i = 0; r == SS_OK && i < in.count; i++) {
        to = (Repos){.out = out, .cap = cap, .count = count};
        snprintf(path, sizeof(path), "/user/installations/%lu/repositories?per_page=30", (unsigned long)in.id[i]);
        r = list(path, onRepo, &to);
    }
    return r;
}

static void onOneRepo(GhJson *j, const char *key, const char *value)
{
    GhRepo *r = j->ctx;
    if (j->depth != 1) return;
    if (strcmp(key, "full_name") == 0) snprintf(r->name, sizeof(r->name), "%.140s", value);
    if (strcmp(key, "private") == 0) r->closed = strcmp(value, "true") == 0;
    if (strcmp(key, "default_branch") == 0) snprintf(r->branch, sizeof(r->branch), "%.63s", value);
}

static void onUser(GhJson *j, const char *key, const char *value)
{
    if (j->depth == 1 && strcmp(key, "login") == 0) snprintf(j->ctx, 48, "%.47s", value);
}

static SsResult oneRepo(const char *method, const char *path, const char *body, GhRepo *out, int *status)
{
    static GhJson j;
    memset(&j, 0, sizeof(j));
    memset(out, 0, sizeof(*out));
    j.on = onOneRepo;
    j.ctx = out;
    GhCall c = {.method = method, .path = path, .accept = "application/vnd.github+json", .body = body, .len = body ? (uint32_t)strlen(body) : 0,
                .maxReply = 1u << 20, .sink = ghJson, .ctx = &j};
    SsResult r = ghCall(&c, status);
    if (r != SS_OK || (*status != 200 && *status != 201)) return r;
    *status = 200;
    return out->name[0] && out->branch[0] ? SS_OK : SS_ERR_PROTO;
}

SsResult ghAuto(const char *prefer, GhRepo *out, int *status)
{
    static const char make[] = "{\"name\":\"" GH_REPO_NAME "\",\"private\":true,\"description\":\"3DS saves, kept by Resume\"}";
    static GhJson j;
    char path[180], user[48] = "";
    bool renamed = false;
    SsResult r;
    if (prefer[0]) {
        snprintf(path, sizeof(path), "/repos/%s", prefer);
        r = oneRepo("GET", path, NULL, out, status);
        if (r != SS_OK || *status == 200) return r;
        renamed = *status == 301;
        if (!renamed && *status != 404) return ghFailed(*status);
    }
    memset(&j, 0, sizeof(j));
    j.on = onUser;
    j.ctx = user;
    GhCall c = {.method = "GET", .path = "/user", .accept = "application/vnd.github+json", .maxReply = 65536, .sink = ghJson, .ctx = &j};
    r = ghCall(&c, status);
    if (r != SS_OK) return r;
    if (*status != 200) return ghFailed(*status);
    if (!user[0]) return SS_ERR_PROTO;
    // If missing, it is created. If it turns out to exist while creating it (another console, or
    // the response was cut off), look again.
    for (int tries = 0; ; tries++) {
        static const char *const names[] = {GH_REPO_NAME, GH_REPO_OLD};
        for (int i = 0; i < 2; i++) {
            snprintf(path, sizeof(path), "/repos/%s/%s", user, names[i]);
            r = oneRepo("GET", path, NULL, out, status);
            if (r != SS_OK || *status == 200) return r;
            if (*status == 301) renamed = true;
            else if (*status != 404) return ghFailed(*status);
        }
        // Renamed to something else: no second one is created behind the user's back.
        if (renamed) { *status = 301; return SS_OK; }
        if (tries == 2) return ghFailed(*status);
        r = oneRepo("POST", "/user/repos", make, out, status);
        if (r != SS_OK || *status == 200) return r;
        if (*status != 422) return ghFailed(*status);
    }
}

typedef struct { const char *name; const SsConfig *old; SsConfig *out; } JoinCtx;

static void planJoin(void *ctx, GhPlan *p)
{
    const JoinCtx *x = ctx;
    GhDevice d;
    uint8_t rnd[32];
    uint32_t used = 0;
    snprintf(x->out->acct, sizeof(x->out->acct), "%.16s", g_ghIndex.text + 11);
    // The account number is what counts: the repository may have been renamed.
    if (x->old && x->old->repo[0] && strcmp(x->old->acct, x->out->acct) == 0 && ghDevice(x->old->device, &d)) {
        strcpy(x->out->device, x->old->device);
        return;
    }
    if (p->tries && x->out->device[0] && ghDevice(x->out->device, &d)) return; // it had already arrived
    for (const char *l = NULL; (l = ghNext(&g_ghIndex, l));) if (ghDeviceParse(l, &d)) used |= 1u << d.slot;
    memset(&d, 0, sizeof(d));
    while (d.slot < 32 && used >> d.slot & 1) d.slot++;
    if (d.slot == 32) { p->status = 413; return; }
    plRandom(rnd);
    toHex(rnd, 8, d.id);
    strcpy(x->out->device, d.id);
    ghWord(x->name[0] ? x->name : "3DS", d.name, sizeof(d.name));
    strcpy(d.design, "-");
    d.seen = g_ghDate;
    if (!ghPutDevice(&d) || !ghChangeIndex(p)) { p->status = 413; return; }
    snprintf(p->message, sizeof(p->message), "New console: %.60s", x->name);
}

static const char s_readme[] =
    "# 3DS saves\n\n[Resume](https://github.com/Alexeido/resume-3ds) keeps the saves of your consoles here.\n"
    "There is nothing to do: every time a save is uploaded, a new commit appears.\n\n"
    "- `index.txt`: the latest save of each game, and your consoles.\n- `history/`: the versions of each game.\n"
    "- `saves/`: the saves.\n- `library.txt` and `icons/`: which games each console has.\n\n"
    "Keep it **private**. If you delete it, the saves in the cloud are lost; the ones on your consoles are not.\n";

// A single file. It is the only way to write to an empty repository.
static SsResult putFile(const char *repo, const char *path, const char *text, const char *message, int *status)
{
    static const char k[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    static char body[2048];
    char url[260];
    size_t len = strlen(text), n = (size_t)sprintf(body, "{\"message\":\"%s\",\"content\":\"", message);
    for (size_t i = 0; i < len && n + 8 < sizeof(body); i += 3) {
        uint32_t v = (uint32_t)(uint8_t)text[i] << 16 | (i + 1 < len ? (uint32_t)(uint8_t)text[i + 1] << 8 : 0) | (i + 2 < len ? (uint8_t)text[i + 2] : 0);
        body[n++] = k[v >> 18];
        body[n++] = k[v >> 12 & 63];
        body[n++] = i + 1 < len ? k[v >> 6 & 63] : '=';
        body[n++] = i + 2 < len ? k[v & 63] : '=';
    }
    strcpy(body + n, "\"}");
    snprintf(url, sizeof(url), "/repos/%s/contents/%s", repo, path);
    GhCall c = {.method = "PUT", .path = url, .accept = "application/vnd.github+json", .body = body, .len = (uint32_t)n + 2, .maxReply = 65536};
    return ghCall(&c, status);
}

SsResult ghJoin(const GhRepo *repo, const char *name, const SsConfig *old, SsConfig *out)
{
    static const char ok[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-/";
    char text[48], hex[20];
    uint8_t rnd[32];
    int status;
    JoinCtx x = {name, old, out};
    memset(out, 0, sizeof(*out));
    if (!strchr(repo->name, '/') || strspn(repo->name, ok) != strlen(repo->name) || strspn(repo->branch, ok) != strlen(repo->branch)) return SS_ERR_SERVER;
    strcpy(out->repo, repo->name);
    strcpy(out->branch, repo->branch);
    strcpy(out->host, "api.github.com");
    out->port = 443;
    out->tls = true;
    ghForget();
    ghUse(out);
    SsResult r = ghLoad(true);
    if (r == SS_ERR_AUTH) { // brand new: the index goes first, with a random account number
        plRandom(rnd);
        toHex(rnd, 8, hex);
        snprintf(text, sizeof(text), "SaveSync 1 %s 0\n", hex);
        r = putFile(repo->name, "index.txt", text, "Resume", &status);
        if (r != SS_OK) return r;
        // 422: another console has just done it. Theirs will do.
        if (status != 201 && status != 409 && status != 422) return ghFailed(status);
        if (status == 201) { r = putFile(repo->name, "README.md", s_readme, "What this is", &status); if (r != SS_OK) return r; }
        r = ghLoad(true);
    }
    if (r == SS_OK) r = ghEdit(planJoin, &x, &status);
    if (r != SS_OK) return r;
    if (status != 200) return SS_ERR_SERVER;
    return ghSaveTokens() ? SS_OK : SS_ERR_IO;
}
