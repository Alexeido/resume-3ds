#include "github.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include "engine.h"
#include "http.h"
#include "pack.h"
#include "sha256.h"

#define KEEP_VERSIONS 30 // same as the server; plus the pinned ones

const char *g_ghApi = "api.github.com", *g_ghWeb = "github.com";
uint16_t g_ghPort = 443;
NetKind g_ghKind = NET_TLS_CHECK;

static char s_indexText[96 * 1024], s_histText[32 * 1024];
GhText g_ghIndex = {s_indexText, 0, sizeof(s_indexText)}, g_ghHist = {s_histText, 0, sizeof(s_histText)};
char g_ghAccess[720], g_ghRefresh[720], g_ghClient[64];
uint32_t g_ghDate;

static const SsConfig *s_cfg;
static char s_repo[141];  // who owns the index held in memory...
static char s_head[41];   // ...and from which commit; empty: not valid
static uint32_t s_seq;    // the highest number seen in the index header
static bool s_unsaved;    // the new token could not be saved to the SD card
static char s_said[161]; // what GitHub answered to a request it didn't accept, for the log
static bool s_onWeb;      // which of the two the connection is open to

void ghForget(void) { s_head[0] = '\0'; }

void ghUse(const SsConfig *cfg)
{
    if (strcmp(s_repo, cfg->repo) != 0) { ghForget(); s_seq = 0; }
    snprintf(s_repo, sizeof(s_repo), "%s", cfg->repo);
    s_cfg = cfg;
}

// ---- JSON ----

static void jsonEnd(GhJson *j)
{
    if (j->have) j->on(j, j->key, j->str);
    j->have = false;
    j->len = 0;
    j->key[0] = '\0';
}

static void jsonChar(GhJson *j, char c)
{
    if (j->len + 1 < sizeof(j->str)) j->str[j->len++] = c;
    j->str[j->len] = '\0';
}

bool ghJson(void *json, const void *data, uint32_t len)
{
    GhJson *j = json;
    for (const char *p = data; len--; p++) {
        char c = *p;
        if (j->inString) {
            if (j->esc > 1) { // \uXXXX
                char hex[2] = {c, 0};
                j->uni = j->uni << 4 | (strtoul(hex, NULL, 16) & 15);
                if (--j->esc == 1) { jsonChar(j, j->uni < 0x80 ? (char)j->uni : '?'); j->esc = 0; }
            } else if (j->esc) {
                static const char from[] = "nrtbf", to[] = "\n\r\t\b\f";
                const char *k = strchr(from, c);
                if (c == 'u') { j->esc = 5; j->uni = 0; continue; }
                jsonChar(j, k && c ? to[k - from] : c);
                j->esc = 0;
            } else if (c == '\\') j->esc = 1;
            else if (c == '"') j->inString = false;
            else jsonChar(j, c);
            continue;
        }
        switch (c) {
        case '"': j->inString = j->have = true; j->len = 0; j->str[0] = '\0'; break;
        case ':': snprintf(j->key, sizeof(j->key), "%.*s", (int)sizeof(j->key) - 1, j->str); j->have = false; j->len = 0; break;
        case ',': jsonEnd(j); break;
        case '{': case '[': j->depth++; j->have = false; j->len = 0; j->key[0] = '\0'; break;
        case '}': case ']': jsonEnd(j); j->depth--; break;
        case ' ': case '\n': case '\r': case '\t': break;
        default: if (!j->have) { j->have = true; j->len = 0; } jsonChar(j, c);
        }
    }
    return true;
}

bool ghCollect(void *text, const void *data, uint32_t len)
{
    GhText *t = text;
    if (len >= t->cap - t->len) return false;
    memcpy(t->text + t->len, data, len);
    t->len += len;
    t->text[t->len] = '\0';
    return true;
}

// ---- Token ----
//
// It lasts 8 hours and is renewed with another one that works only once. The clock is not used:
// it is renewed when GitHub says it is no longer valid. The app and the module may want to do it
// at the same time, and then only one succeeds: the other waits to see it on the SD card.

static bool tokenOk(const char *s) { return *s && strspn(s, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-.") == strlen(s); }

bool ghLoadTokens(void)
{
    static char b[1600];
    PlFile f;
    uint32_t n;
    if (s_unsaved) { ghSaveTokens(); return true; }
    // Replacing it is deleting and renaming: in between, or if the console is turned off right there, it is
    // in the other one, already whole. And the third time, because it may have just been renamed.
    bool other = false;
    if (!plOpenRead(GH_TOKEN_FILE, &f, &n) && !(other = plOpenRead(GH_TOKEN_FILE ".new", &f, &n)) && !plOpenRead(GH_TOKEN_FILE, &f, &n)) return false;
    bool ok = n < sizeof(b) && plRead(f, 0, b, n) && (!other || (n && b[n - 1] == '\n'));
    plClose(f);
    const char *p = b, *end = b + n;
    ok = ok && ssWord(&p, end, g_ghClient, sizeof(g_ghClient)) && ssWord(&p, end, g_ghAccess, sizeof(g_ghAccess)) &&
         ssWord(&p, end, g_ghRefresh, sizeof(g_ghRefresh)) && tokenOk(g_ghClient) && tokenOk(g_ghAccess) && tokenOk(g_ghRefresh);
    memset(b, 0, sizeof(b));
    return ok;
}

bool ghSaveTokens(void)
{
    static char b[1600];
    PlFile f;
    int n = snprintf(b, sizeof(b), "%s %s %s\n", g_ghClient, g_ghAccess, g_ghRefresh[0] ? g_ghRefresh : "-");
    bool ok = n > 0 && n < (int)sizeof(b) && plOpenWrite(GH_TOKEN_FILE ".new", &f);
    if (ok) {
        ok = plWrite(f, 0, b, (uint32_t)n);
        ok = plClose(f) && ok && plRename(GH_TOKEN_FILE ".new", GH_TOKEN_FILE);
    }
    s_unsaved = !ok;
    return ok;
}

void ghSignOut(void)
{
    plDelete(GH_TOKEN_FILE ".new");
    plDelete(GH_TOKEN_FILE);
    memset(g_ghAccess, 0, sizeof(g_ghAccess));
    memset(g_ghRefresh, 0, sizeof(g_ghRefresh));
    s_unsaved = false;
    ghForget();
}

static void onToken(GhJson *j, const char *key, const char *value)
{
    char (*out)[720] = j->ctx;
    if (strcmp(key, "access_token") == 0) snprintf(out[0], sizeof(out[0]), "%s", value);
    if (strcmp(key, "refresh_token") == 0) snprintf(out[1], sizeof(out[1]), "%s", value);
}

static bool nap(int ms)
{
    for (; ms > 0 && !plCancelled(); ms -= 100) usleep(100 * 1000);
    return ms <= 0;
}

static SsResult renew(void)
{
    static char old[720], got[2][720], body[1024];
    static GhJson j;
    int status;
    strcpy(old, g_ghAccess);
    if (!s_unsaved && ghLoadTokens() && strcmp(old, g_ghAccess) != 0) return SS_OK; // the other one already did it
    if (strcmp(g_ghRefresh, "-") == 0 || !g_ghRefresh[0]) return SS_ERR_AUTH;
    memset(got, 0, sizeof(got));
    memset(&j, 0, sizeof(j));
    j.on = onToken;
    j.ctx = got;
    int n = snprintf(body, sizeof(body), "client_id=%s&grant_type=refresh_token&refresh_token=%s", g_ghClient, g_ghRefresh);
    if (n >= (int)sizeof(body)) return SS_ERR_AUTH;
    GhCall c = {.method = "POST", .path = "/login/oauth/access_token", .accept = "application/json", .web = true, .once = true,
                .body = body, .len = (uint32_t)n, .maxReply = 8192, .sink = ghJson, .ctx = &j};
    SsResult r = ghCall(&c, &status);
    if (r != SS_OK) return r;
    if (status >= 500 || status == 429) return SS_ERR_NET;
    if (status == 200 && tokenOk(got[0]) && tokenOk(got[1])) {
        strcpy(g_ghAccess, got[0]);
        strcpy(g_ghRefresh, got[1]);
        if (!ghSaveTokens()) plLog("no se pudo guardar el permiso de GitHub en la SD");
        return SS_OK;
    }
    for (int i = 0; i < 8 && !s_unsaved; i++) { // with slow Wi-Fi it takes a while
        if (!nap(700)) return SS_CANCELLED;
        if (ghLoadTokens() && strcmp(old, g_ghAccess) != 0) return SS_OK;
    }
    return SS_ERR_AUTH;
}

// ---- Requests ----

// The beginning of an error message, on a single line.
static void remember(const char *d, uint32_t len)
{
    size_t n = strlen(s_said);
    for (; len && n + 1 < sizeof(s_said); d++, len--) {
        bool blank = (unsigned char)*d <= ' ';
        if (!blank || (n && s_said[n - 1] != ' ')) s_said[n++] = blank ? ' ' : *d;
    }
    s_said[n] = '\0';
}

static SsResult attempt(const GhCall *c, int *status, bool *answered)
{
    static char req[2048];
    char len[32] = "";
    Head h;
    const void *data;
    uint32_t total = 0, got;
    s_said[0] = '\0';
    if (strcmp(c->method, "GET") != 0) snprintf(len, sizeof(len), "Content-Length: %lu\r\n", (unsigned long)c->len);
    int n = snprintf(req, sizeof(req), "%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: " SS_AGENT "\r\nAccept: %s\r\n%s%s%s%s\r\n",
                     c->method, c->path, c->web ? g_ghWeb : g_ghApi, c->accept, len,
                     c->web ? "Content-Type: application/x-www-form-urlencoded\r\n" : c->anon ? "X-GitHub-Api-Version: 2022-11-28\r\n" : "X-GitHub-Api-Version: 2022-11-28\r\nAuthorization: Bearer ",
                     c->web || c->anon ? "" : g_ghAccess, c->web || c->anon ? "" : "\r\n");
    if (n < 0 || n >= (int)sizeof(req)) return SS_ERR_PROTO;
    if (netIsOpen() && s_onWeb != c->web) netClose();
    SsResult r = netIsOpen() ? SS_OK : netOpen(c->web ? g_ghWeb : g_ghApi, g_ghPort, g_ghKind);
    s_onWeb = c->web;
    g_netHold = r == SS_OK && c->once;
    if (r == SS_OK) r = netSend(req, (uint32_t)n);
    if (r == SS_OK && c->len) r = c->send ? c->send(c->sendCtx) : netSend(c->body, c->len);
    if (r == SS_OK) r = netFlush();
    if (r == SS_OK) r = httpHead(&h);
    if (r != SS_OK) return r;
    *answered = true;
    if (httpDate(h.date)) g_ghDate = httpDate(h.date);
    bool good = h.status == 200 || h.status == 201;
    for (;;) {
        r = httpBody(&data, &got);
        if (r != SS_OK) return r;
        if (got == 0) break;
        if (got > (good ? c->maxReply : 65536) - total) return SS_ERR_PROTO;
        total += got;
        if (!good) remember(data, got);
        if (good && c->sink && !c->sink(c->ctx, data, got)) return SS_ERR_IO;
    }
    if (h.close) netClose();
    *status = h.status;
    return SS_OK;
}

SsResult ghCall(const GhCall *c, int *status)
{
    SsResult r = SS_OK;
    for (int tries = 0; tries < 2; tries++) {
        bool reused = netIsOpen(), answered = false;
        *status = 0;
        if (c->once) netClose(); // make sure it isn't one that may already be closed
        r = attempt(c, status, &answered);
        g_netHold = false;
        if (r != SS_OK) netClose();
        // An idle connection may already be closed. Repeating a commit is not dangerous: the
        // second one is rejected if the first one arrived.
        if (r == SS_ERR_NET && reused && !answered && !c->once) {
            r = attempt(c, status, &answered);
            if (r != SS_OK) netClose();
        }
        if (r != SS_OK || *status != 401 || c->web || c->anon || tries) break;
        r = renew();
        if (r != SS_OK) break;
    }
    return r;
}

SsResult ghFailed(int status)
{
    // 404: the repository is gone or access was removed. 409: it is empty.
    if (status == 401 || status == 404 || status == 409 || status == 422) return SS_ERR_AUTH;
    if (status >= 500) return SS_ERR_NET;
    if (status >= 300 && status < 400) return SS_ERR_AUTH; // it has been renamed
    return SS_ERR_SERVER; // 403 or 429: too many requests, or blocked account
}

SsResult ghGet(const char *path, SsSink sink, void *ctx, uint32_t max, int *status)
{
    char url[300];
    snprintf(url, sizeof(url), "/repos/%s/contents/%s?ref=%s", s_cfg->repo, path, s_head);
    GhCall c = {.method = "GET", .path = url, .accept = "application/vnd.github.raw+json", .maxReply = max, .sink = sink, .ctx = ctx};
    return ghCall(&c, status);
}

SsResult ghDir(const char *path, void (*on)(GhJson *, const char *, const char *), void *ctx, int *status)
{
    static GhJson j;
    char url[300];
    memset(&j, 0, sizeof(j));
    j.on = on;
    j.ctx = ctx;
    snprintf(url, sizeof(url), "/repos/%s/contents/%s?ref=%s", s_cfg->repo, path, s_head);
    GhCall c = {.method = "GET", .path = url, .accept = "application/vnd.github+json", .maxReply = 2u << 20, .sink = ghJson, .ctx = &j};
    return ghCall(&c, status);
}

// ghGet is only good for text and for files with zeros in them, like the saves (their header has some):
// GitHub takes any other one for text in an old encoding, and sends it converted to UTF-8.
SsResult ghBlob(const char *sha, SsSink sink, void *ctx, uint32_t max, int *status)
{
    char url[300];
    snprintf(url, sizeof(url), "/repos/%s/git/blobs/%s", s_cfg->repo, sha);
    GhCall c = {.method = "GET", .path = url, .accept = "application/vnd.github.raw+json", .maxReply = max, .sink = sink, .ctx = ctx};
    return ghCall(&c, status);
}

// ---- Index text ----

void ghWord(const char *s, char *out, size_t cap)
{
    size_t n = 0;
    bool dash = strcmp(s, "-") == 0;
    for (; *s && n + 4 < cap; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == ' ') out[n++] = '+';
        else if (c < 0x20 || c == 0x7F) continue;
        else if (c == '%' || c == '+' || dash) n += (size_t)sprintf(out + n, "%%%02X", c);
        else out[n++] = (char)c;
    }
    if (!n) out[n++] = '-';
    out[n] = '\0';
}

void ghPlain(const char *w, char *out, size_t cap)
{
    size_t n = 0;
    uint8_t b;
    if (strcmp(w, "-") == 0) w = "";
    for (; *w && n + 1 < cap; w++) {
        if (*w == '%' && fromHex(w + 1, &b, 1)) { out[n++] = (char)b; w += 2; }
        else out[n++] = *w == '+' ? ' ' : *w;
    }
    out[n] = '\0';
}

bool ghFromHex(const char *hex, char *word, size_t cap)
{
    char s[256];
    size_t n = strlen(hex) / 2;
    if (strcmp(hex, "-") == 0) n = 0;
    else if (strlen(hex) % 2 || n >= sizeof(s) || !fromHex(hex, (uint8_t *)s, n)) return false;
    s[n] = '\0';
    ghWord(s, word, cap);
    return true;
}

void ghToHex(const char *word, char *hex, size_t cap)
{
    char s[256];
    ghPlain(word, s, sizeof(s));
    size_t n = strlen(s);
    if (n * 2 >= cap) n = (cap - 1) / 2;
    if (n) toHex((uint8_t *)s, n, hex); else strcpy(hex, "-");
}

const char *ghNext(const GhText *t, const char *line)
{
    if (!line) return t->len ? t->text : NULL;
    const char *nl = memchr(line, '\n', (size_t)(t->text + t->len - line));
    return nl && nl + 1 < t->text + t->len ? nl + 1 : NULL;
}

static const char *lineEnd(const char *p) { const char *nl = strchr(p, '\n'); return nl ? nl : p + strlen(p); }

// Changes the line starting with `key`, or adds it at the end (at the start if `front`).
static bool setLine(GhText *t, const char *key, const char *line, bool front)
{
    uint32_t k = (uint32_t)strlen(key), n = (uint32_t)strlen(line), at = front ? 0 : t->len, old = 0;
    for (const char *p = NULL; (p = ghNext(t, p));) {
        if (strncmp(p, key, k) != 0) continue;
        const char *q = ghNext(t, p);
        at = (uint32_t)(p - t->text);
        old = (q ? (uint32_t)(q - t->text) : t->len) - at;
        break;
    }
    if (t->len - old + n >= t->cap) return false;
    memmove(t->text + at + n, t->text + at + old, t->len - at - old);
    memcpy(t->text + at, line, n);
    t->len = t->len - old + n;
    t->text[t->len] = '\0';
    return true;
}

bool ghGameParse(const char *p, GhGame *g)
{
    char w[20];
    const char *end = lineEnd(p);
    memset(g, 0, sizeof(*g));
    return ssWord(&p, end, w, sizeof(w)) && strcmp(w, "g") == 0 && ssWord(&p, end, w, sizeof(w)) && ssParseTid(w, strlen(w), &g->tid) &&
           ssIsGameTitle(g->tid) && ssNumber(&p, end, &g->selected) && ssNumber(&p, end, &g->version) && ssNumber(&p, end, &g->file) &&
           ssWord(&p, end, g->digest, sizeof(g->digest)) && strlen(g->digest) == 64 && ssNumber(&p, end, &g->size) &&
           ssNumber(&p, end, &g->created) && ssNumber(&p, end, &g->saved) && ssWord(&p, end, g->dev, sizeof(g->dev)) &&
           ssWord(&p, end, g->devName, sizeof(g->devName)) && ssWord(&p, end, g->design, sizeof(g->design)) &&
           ssWord(&p, end, g->name, sizeof(g->name));
}

bool ghFind(uint64_t tid, GhGame *g)
{
    char key[24] = "g ";
    ssFormatTid(tid, key + 2);
    for (const char *p = NULL; (p = ghNext(&g_ghIndex, p));) if (strncmp(p, key, 18) == 0 && ghGameParse(p, g)) return true;
    memset(g, 0, sizeof(*g));
    g->tid = tid;
    memset(g->digest, '0', 64);
    strcpy(g->dev, "-");
    strcpy(g->devName, "-");
    strcpy(g->design, "-");
    strcpy(g->name, "-");
    return false;
}

bool ghPut(const GhGame *g)
{
    static char line[700];
    char key[24] = "g ";
    ssFormatTid(g->tid, key + 2);
    int n = snprintf(line, sizeof(line), "%s %lu %lu %lu %s %lu %lu %lu %s %s %s %s\n", key, (unsigned long)g->selected, (unsigned long)g->version,
                     (unsigned long)g->file, g->digest, (unsigned long)g->size, (unsigned long)g->created, (unsigned long)g->saved, g->dev,
                     g->devName, g->design, g->name);
    return n > 0 && n < (int)sizeof(line) && setLine(&g_ghIndex, key, line, false);
}

bool ghDeviceParse(const char *p, GhDevice *d)
{
    char w[4];
    const char *end = lineEnd(p);
    memset(d, 0, sizeof(*d));
    if (!ssWord(&p, end, w, sizeof(w)) || strcmp(w, "d") != 0 || !ssNumber(&p, end, &d->slot) || d->slot >= 32 || !ssWord(&p, end, d->id, sizeof(d->id)) ||
        !ssWord(&p, end, d->name, sizeof(d->name)) || !ssWord(&p, end, d->design, sizeof(d->design)) || !ssNumber(&p, end, &d->seen)) return false;
    if (!ssWord(&p, end, d->hw, sizeof(d->hw))) d->hw[0] = '\0'; // written by an older version
    return true;
}

bool ghDevice(const char *id, GhDevice *d)
{
    for (const char *p = NULL; (p = ghNext(&g_ghIndex, p));) if (ghDeviceParse(p, d) && strcmp(d->id, id) == 0) return true;
    memset(d, 0, sizeof(*d));
    return false;
}

bool ghPutDevice(const GhDevice *d)
{
    char key[16], line[220];
    snprintf(key, sizeof(key), "d %lu ", (unsigned long)d->slot);
    int n = snprintf(line, sizeof(line), "%s%s %s %s %lu%s%s\n", key, d->id, d->name, d->design, (unsigned long)d->seen, d->hw[0] ? " " : "", d->hw);
    return n > 0 && n < (int)sizeof(line) && setLine(&g_ghIndex, key, line, false);
}

void ghDropDevice(uint32_t slot)
{
    char key[16];
    snprintf(key, sizeof(key), "d %lu ", (unsigned long)slot);
    setLine(&g_ghIndex, key, "", false);
}

// "x <id>": removed from another one. Not being in the list isn't enough to sign out: right after
// joining, GitHub may still answer with the previous list.
#define GH_REMOVED 16 // the oldest ones are forgotten
static bool isRemoved(const char *id)
{
    char w[20];
    for (const char *l = NULL; (l = ghNext(&g_ghIndex, l));) {
        const char *p = l + 2;
        if (strncmp(l, "x ", 2) == 0 && ssWord(&p, lineEnd(l), w, sizeof(w)) && strcmp(w, id) == 0) return true;
    }
    return false;
}

bool ghMarkRemoved(const char *id)
{
    char line[24];
    int n = 0;
    for (const char *l = NULL; (l = ghNext(&g_ghIndex, l));) n += strncmp(l, "x ", 2) == 0;
    if (n >= GH_REMOVED) setLine(&g_ghIndex, "x ", "", false);
    snprintf(line, sizeof(line), "x %.16s\n", id);
    return setLine(&g_ghIndex, line, line, false);
}

bool ghVersionParse(const char *p, GhVersion *v)
{
    char w[4];
    const char *end = lineEnd(p);
    memset(v, 0, sizeof(*v));
    return ssWord(&p, end, w, sizeof(w)) && strcmp(w, "v") == 0 && ssNumber(&p, end, &v->version) && ssNumber(&p, end, &v->file) && ssNumber(&p, end, &v->size) &&
           ssNumber(&p, end, &v->created) && ssNumber(&p, end, &v->saved) && ssNumber(&p, end, &v->pinned) && ssWord(&p, end, v->dev, sizeof(v->dev)) &&
           ssWord(&p, end, v->devName, sizeof(v->devName)) && ssWord(&p, end, v->design, sizeof(v->design)) &&
           ssWord(&p, end, v->digest, sizeof(v->digest)) && strlen(v->digest) == 64;
}

bool ghPutVersion(const GhVersion *v)
{
    static char line[400];
    char key[16];
    snprintf(key, sizeof(key), "v %lu ", (unsigned long)v->version);
    int n = snprintf(line, sizeof(line), "%s%lu %lu %lu %lu %lu %s %s %s %s\n", key, (unsigned long)v->file, (unsigned long)v->size, (unsigned long)v->created,
                     (unsigned long)v->saved, (unsigned long)v->pinned, v->dev, v->devName, v->design, v->digest);
    return n > 0 && n < (int)sizeof(line) && setLine(&g_ghHist, key, line, true);
}

// ---- Reading ----

SsResult ghLoad(bool fresh)
{
    char url[260], sha[64];
    int status;
    GhText t = {sha, 0, sizeof(sha)};
    if (s_head[0] && !fresh) return SS_OK;
    snprintf(url, sizeof(url), "/repos/%s/commits/%s", s_cfg->repo, s_cfg->branch);
    GhCall c = {.method = "GET", .path = url, .accept = "application/vnd.github.sha", .maxReply = sizeof(sha), .sink = ghCollect, .ctx = &t};
    SsResult r = ghCall(&c, &status);
    if (r != SS_OK) return r == SS_ERR_IO ? SS_ERR_PROTO : r;
    if (status != 200) return ghFailed(status);
    if (t.len != 40 || strspn(sha, "0123456789abcdef") != 40) return SS_ERR_PROTO;
    plServerAlive();
    if (strcmp(sha, s_head) == 0) return SS_OK; // nobody has touched anything
    strcpy(s_head, sha);
    g_ghIndex.len = 0;
    r = ghGet("index.txt", ghCollect, &g_ghIndex, g_ghIndex.cap, &status);
    if (r == SS_OK && status != 200) r = ghFailed(status);
    else if (r == SS_OK && (strncmp(g_ghIndex.text, "SaveSync 1 ", 11) != 0 || g_ghIndex.len < 30)) r = SS_ERR_PROTO;
    if (r == SS_OK) {
        // Right after saving, GitHub might still answer with the previous state: that doesn't mean
        // the cloud went backwards. Leave it for the next pass.
        uint32_t seq = (uint32_t)strtoul(g_ghIndex.text + 28, NULL, 10);
        if (seq < s_seq) r = SS_ERR_NET; else s_seq = seq;
    }
    if (r != SS_OK) ghForget();
    return r == SS_ERR_IO ? SS_ERR_SERVER : r;
}

SsResult ghLoadHistory(uint64_t tid, uint32_t version)
{
    char path[48], t[17];
    int status;
    g_ghHist.len = 0;
    g_ghHist.text[0] = '\0';
    if (!version) return SS_OK;
    ssFormatTid(tid, t);
    snprintf(path, sizeof(path), "history/%s.txt", t);
    SsResult r = ghGet(path, ghCollect, &g_ghHist, g_ghHist.cap, &status);
    if (r == SS_ERR_IO) return SS_ERR_PROTO;
    return r != SS_OK || status == 200 || status == 404 ? r : ghFailed(status);
}

// ---- Saving: one commit ----

GhChange *ghChange(GhPlan *p, const char *fmt, ...)
{
    va_list ap;
    if (p->count == GH_CHANGES) { p->result = SS_ERR_PROTO; return &p->change[GH_CHANGES - 1]; }
    GhChange *c = &p->change[p->count++];
    memset(c, 0, sizeof(*c));
    va_start(ap, fmt);
    vsnprintf(c->path, sizeof(c->path), fmt, ap);
    va_end(ap);
    return c;
}

// index.txt starts with "SaveSync 1 <account> <how many times it has been saved>".
bool ghChangeIndex(GhPlan *p)
{
    char key[32], line[48];
    snprintf(key, sizeof(key), "%.27s", g_ghIndex.text);
    snprintf(line, sizeof(line), "%s %lu\n", key, strtoul(g_ghIndex.text + 28, NULL, 10) + 1);
    if (!setLine(&g_ghIndex, key, line, true)) return false;
    GhChange *c = ghChange(p, "index.txt");
    c->data = g_ghIndex.text;
    c->len = g_ghIndex.len;
    return true;
}

// The message is walked twice: once to know its size and once to send it.
typedef struct { const GhPlan *p; bool measure; uint32_t len; SsResult r; } Out;

static void put(Out *o, const void *d, uint32_t n)
{
    o->len += n;
    if (!o->measure && o->r == SS_OK) o->r = netSend(d, n);
}
static void puts0(Out *o, const char *s) { put(o, s, (uint32_t)strlen(s)); }

static void putTextN(Out *o, const char *s, uint32_t n) // JSON string, quotes included
{
    char b[8];
    uint32_t from = 0;
    puts0(o, "\"");
    for (uint32_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c >= 0x20 && c != '"' && c != '\\') continue;
        put(o, s + from, i - from);
        snprintf(b, sizeof(b), "\\u%04x", c);
        puts0(o, b);
        from = i + 1;
    }
    put(o, s + from, n - from);
    puts0(o, "\"");
}
static void putText(Out *o, const char *s) { putTextN(o, s, (uint32_t)strlen(s)); }

static void putBase64(Out *o, const GhChange *c)
{
    static const char k[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    static uint8_t in[1536];
    static char b[2048];
    if (o->measure) { o->len += (c->len + 2) / 3 * 4; return; }
    for (uint32_t off = 0; off < c->len && o->r == SS_OK;) {
        uint32_t n = c->len - off < sizeof(in) ? c->len - off : sizeof(in), w = 0;
        if (!c->file) memcpy(in, (const uint8_t *)c->data + off, n);
        else if (!plRead(c->file, off, in, n)) { o->r = SS_ERR_IO; return; }
        for (uint32_t i = 0; i < n; i += 3) {
            uint32_t v = (uint32_t)in[i] << 16 | (i + 1 < n ? in[i + 1] << 8 : 0) | (i + 2 < n ? in[i + 2] : 0);
            b[w++] = k[v >> 18];
            b[w++] = k[v >> 12 & 63];
            b[w++] = i + 1 < n ? k[v >> 6 & 63] : '=';
            b[w++] = i + 2 < n ? k[v & 63] : '=';
        }
        put(o, b, w);
        off += n;
        if (c->file) g_ssMoved = off;
    }
}

static void emit(Out *o)
{
    puts0(o, "{\"query\":\"mutation($i:CreateCommitOnBranchInput!){createCommitOnBranch(input:$i){commit{oid}}}\","
             "\"variables\":{\"i\":{\"branch\":{\"repositoryNameWithOwner\":");
    putText(o, s_cfg->repo);
    puts0(o, ",\"branchName\":");
    putText(o, s_cfg->branch);
    puts0(o, "},\"message\":{\"headline\":");
    putText(o, o->p->message);
    puts0(o, "},\"expectedHeadOid\":");
    putText(o, s_head);
    puts0(o, ",\"fileChanges\":{");
    for (int del = 0; del < 2; del++) {
        const char *sep = "";
        puts0(o, del ? "],\"deletions\":[" : "\"additions\":[");
        for (uint32_t i = 0; i < o->p->count; i++) {
            const GhChange *c = &o->p->change[i];
            if (c->del != (del == 1)) continue;
            puts0(o, sep);
            puts0(o, "{\"path\":");
            putText(o, c->path);
            if (!del) { puts0(o, ",\"contents\":\""); putBase64(o, c); puts0(o, "\""); }
            puts0(o, "}");
            sep = ",";
        }
    }
    puts0(o, "]}}}}");
}

static SsResult sendCommit(void *ctx)
{
    Out *o = ctx;
    o->r = SS_OK;
    emit(o);
    return o->r;
}

typedef struct { char oid[41], type[32], text[120]; } Reply;

static void onReply(GhJson *j, const char *key, const char *value)
{
    Reply *r = j->ctx;
    if (strcmp(key, "oid") == 0 && strlen(value) == 40) strcpy(r->oid, value);
    if (strcmp(key, "type") == 0 && !r->type[0]) snprintf(r->type, sizeof(r->type), "%.31s", value);
    if (strcmp(key, "message") == 0 && !r->text[0]) snprintf(r->text, sizeof(r->text), "%.119s", value);
}

// ---- Saving: piece by piece ----
//
// GitHub hangs up on the mutation above, with a 499, if it takes more than 5 s to arrive (measured on
// 2027-01-01): over the Wi-Fi of a 3DS that is some 400 KB, and much less if the signal is bad. Its Git
// routes do wait, so what is big goes through them. Nothing shows in the repository until the last request,
// which moves the branch; and GitHub only accepts it if nobody else has moved it.

static uint32_t s_easy = 128 * 1024; // what should arrive in time in a single request; less after a 499
static struct { char repo[141], digest[65], sha[41]; } s_sent; // the last save: if something fails later, it isn't sent again
static char s_blob[GH_CHANGES][41];  // where each change is, or empty: it goes inside the tree

typedef enum { STEP_BLOB, STEP_TREE, STEP_COMMIT, STEP_BRANCH } StepKind;
typedef struct { Out o; StepKind kind; const GhChange *c; const char *sha; } Step;
typedef struct { char sha[41], tree[41]; } Made;

// The text of a JSON must be UTF-8: a name cut halfway through a letter isn't, and would arrive changed.
static bool isText(const GhChange *c)
{
    const uint8_t *p = c->data;
    if (c->file) return false;
    for (uint32_t i = 0; i < c->len;) {
        uint32_t more = p[i] < 0x80 ? 0 : p[i] >= 0xC2 && p[i] < 0xE0 ? 1 : (p[i] & 0xF0) == 0xE0 ? 2 : p[i] >= 0xF0 && p[i] < 0xF5 ? 3 : 9;
        if (!p[i] || more == 9 || more >= c->len - i) return false;
        if ((p[i] == 0xE0 && p[i + 1] < 0xA0) || (p[i] == 0xED && p[i + 1] > 0x9F) || (p[i] == 0xF0 && p[i + 1] < 0x90) || (p[i] == 0xF4 && p[i + 1] > 0x8F)) return false;
        for (i++; more; more--, i++) if ((p[i] & 0xC0) != 0x80) return false;
    }
    return true;
}

static void emitStep(Step *s)
{
    Out *o = &s->o;
    switch (s->kind) {
    case STEP_BLOB:
        puts0(o, "{\"encoding\":\"base64\",\"content\":\"");
        putBase64(o, s->c);
        puts0(o, "\"}");
        break;
    case STEP_TREE:
        puts0(o, "{\"base_tree\":");
        putText(o, s->sha);
        puts0(o, ",\"tree\":[");
        for (uint32_t i = 0; i < o->p->count; i++) {
            const GhChange *c = &o->p->change[i];
            puts0(o, i ? ",{\"path\":" : "{\"path\":");
            putText(o, c->path);
            puts0(o, ",\"mode\":\"100644\",\"type\":\"blob\",");
            if (c->del) puts0(o, "\"sha\":null");
            else if (s_blob[i][0]) { puts0(o, "\"sha\":"); putText(o, s_blob[i]); }
            else { puts0(o, "\"content\":"); putTextN(o, c->data, c->len); }
            puts0(o, "}");
        }
        puts0(o, "]}");
        break;
    case STEP_COMMIT:
        puts0(o, "{\"message\":");
        putText(o, o->p->message);
        puts0(o, ",\"tree\":");
        putText(o, s->sha);
        puts0(o, ",\"parents\":[");
        putText(o, s_head);
        puts0(o, "]}");
        break;
    case STEP_BRANCH:
        puts0(o, "{\"sha\":");
        putText(o, s->sha);
        puts0(o, ",\"force\":false}");
    }
}

static SsResult sendStep(void *ctx)
{
    Step *s = ctx;
    s->o.r = SS_OK;
    emitStep(s);
    return s->o.r;
}

static void onMade(GhJson *j, const char *key, const char *value)
{
    Made *m = j->ctx;
    const char *t = strcmp(key, "url") == 0 ? strstr(value, "/git/trees/") : NULL;
    if (j->depth == 1 && strcmp(key, "sha") == 0 && strlen(value) == 40) strcpy(m->sha, value);
    if (t && strlen(t + 11) == 40) strcpy(m->tree, t + 11);
}

// `s` NULL: only asks. Whatever it answers ends up in `m`.
static SsResult git(const char *method, const char *what, Step *s, Made *m, int *status)
{
    static GhJson j;
    static char url[300];
    memset(&j, 0, sizeof(j));
    memset(m, 0, sizeof(*m));
    j.on = onMade;
    j.ctx = m;
    snprintf(url, sizeof(url), "/repos/%s/git/%s", s_cfg->repo, what);
    GhCall c = {.method = method, .path = url, .accept = "application/vnd.github+json", .maxReply = 1u << 20, .sink = ghJson, .ctx = &j};
    if (s) {
        s->o.measure = true;
        s->o.len = 0;
        emitStep(s);
        s->o.measure = false;
        c.len = s->o.len;
        c.send = sendStep;
        c.sendCtx = s;
    }
    uint32_t since = plNow();
    SsResult r = ghCall(&c, status);
    if (r != SS_OK || (*status != 200 && *status != 201))
        plLog("GitHub no lo ha guardado: %s %.7s: %d, %lu KB en %lu s: %s", method, what, *status, (unsigned long)(c.len / 1024),
              (unsigned long)(plNow() - since), r != SS_OK ? ssResultText(r) : s_said);
    if (r != SS_OK) return r;
    if (*status != 200 && *status != 201) return ghFailed(*status);
    return m->sha[0] || strcmp(method, "PATCH") == 0 ? SS_OK : SS_ERR_PROTO;
}

static SsResult commitPieces(const GhPlan *p, bool *stale)
{
    static Made m;
    static char what[90], sha[41];
    int status;
    bool again = false; // a save that was already there
    SsResult r;
    Step s = {.o = {.p = p}, .kind = STEP_BLOB};
    for (uint32_t i = 0; i < p->count; i++) {
        const GhChange *c = &p->change[i];
        s_blob[i][0] = '\0';
        if (c->del || isText(c)) continue;
        if (c->digest && strcmp(s_sent.digest, c->digest) == 0 && strcmp(s_sent.repo, s_cfg->repo) == 0) {
            strcpy(s_blob[i], s_sent.sha);
            again = true;
            continue;
        }
        s.c = c;
        r = git("POST", "blobs", &s, &m, &status);
        if (r != SS_OK) return r;
        strcpy(s_blob[i], m.sha);
        if (!c->digest) continue;
        snprintf(s_sent.repo, sizeof(s_sent.repo), "%s", s_cfg->repo);
        snprintf(s_sent.digest, sizeof(s_sent.digest), "%s", c->digest);
        strcpy(s_sent.sha, m.sha);
    }
    snprintf(what, sizeof(what), "commits/%s", s_head);
    r = git("GET", what, NULL, &m, &status);
    if (r != SS_OK) return r;
    if (!m.tree[0]) return SS_ERR_PROTO;
    strcpy(sha, m.tree);
    s.kind = STEP_TREE;
    s.sha = sha;
    r = git("POST", "trees", &s, &m, &status);
    if (r != SS_OK && again) { s_sent.digest[0] = '\0'; return r == SS_ERR_AUTH ? SS_ERR_NET : r; } // GitHub may have thrown it away: it is sent once more
    if (r != SS_OK) return r;
    strcpy(sha, m.sha);
    s.kind = STEP_COMMIT;
    r = git("POST", "commits", &s, &m, &status);
    if (r != SS_OK) return r;
    strcpy(sha, m.sha);
    s.kind = STEP_BRANCH;
    snprintf(what, sizeof(what), "refs/heads/%s", s_cfg->branch);
    r = git("PATCH", what, &s, &m, &status);
    if (r == SS_ERR_AUTH && status == 422 && strstr(s_said, "fast forward")) { *stale = true; return SS_OK; }
    if (r == SS_OK) strcpy(s_head, sha);
    return r;
}

static SsResult commit(const GhPlan *p, bool *stale)
{
    static GhJson j;
    Reply reply = {{0}, {0}, {0}};
    int status;
    Out o = {.p = p, .measure = true};
    *stale = false;
    emit(&o);
    if (o.len > s_easy) return commitPieces(p, stale);
    memset(&j, 0, sizeof(j));
    j.on = onReply;
    j.ctx = &reply;
    GhCall c = {.method = "POST", .path = "/graphql", .accept = "application/json", .len = o.len, .send = sendCommit, .sendCtx = &o,
                .maxReply = 65536, .sink = ghJson, .ctx = &j};
    o.measure = false;
    uint32_t since = plNow();
    SsResult r = ghCall(&c, &status);
    if (r != SS_OK || status != 200) // how big it was and how long it took: a slow console may be why
        plLog("GitHub no lo ha guardado: %d, %lu KB en %lu s: %s", status, (unsigned long)(c.len / 1024), (unsigned long)(plNow() - since),
              r != SS_OK ? ssResultText(r) : s_said);
    if (r != SS_OK) return r;
    if (status == 499) {
        netClose(); // GitHub no longer listens there, although it doesn't say so: 15 s would go by waiting for it
        s_easy = c.len / 2;
        return commitPieces(p, stale);
    }
    if (status != 200) return ghFailed(status);
    if (reply.oid[0]) { strcpy(s_head, reply.oid); return SS_OK; }
    if (strcmp(reply.type, "STALE_DATA") == 0) { *stale = true; return SS_OK; }
    plLog("GitHub no lo ha guardado: %lu KB en %lu s: %s %s", (unsigned long)(c.len / 1024), (unsigned long)(plNow() - since), reply.type, reply.text);
    if (strcmp(reply.type, "NOT_FOUND") == 0 || strcmp(reply.type, "FORBIDDEN") == 0) return SS_ERR_AUTH;
    return SS_ERR_SERVER;
}

SsResult ghEdit(void (*plan)(void *ctx, GhPlan *p), void *ctx, int *status)
{
    static GhPlan p;
    int lost = 0;
    for (int i = 0; i < 6; i++) {
        bool stale;
        if (i && !nap(300 * i)) return SS_CANCELLED;
        SsResult r = ghLoad(false);
        if (r != SS_OK) return r;
        memset(&p, 0, sizeof(p));
        p.status = 200;
        p.tries = i;
        plan(ctx, &p);
        *status = p.status;
        if (p.result != SS_OK || p.status != 200) { ghForget(); return p.result; }
        if (!p.count) return SS_OK;
        r = commit(&p, &stale);
        if (r == SS_OK && !stale) { s_seq = (uint32_t)strtoul(g_ghIndex.text + 28, NULL, 10); return SS_OK; }
        ghForget(); // the one in memory has changes that are not saved
        // If it is cut off without a response it may have been saved: read again and `plan` will see it.
        if (r != SS_OK && (r != SS_ERR_NET || lost++)) return r;
    }
    return SS_ERR_NET;
}

// ---- /v1/sync ----

typedef struct { const SsReq *q; } SyncCtx;

static void planSync(void *ctx, GhPlan *p)
{
    static GhGame g;
    static char hex[260], name[250];
    const SsReq *q = ((SyncCtx *)ctx)->q;
    const char *s = q->text, *end = q->text + q->len;
    uint32_t selected = 0;
    bool dirty = false;
    GhDevice me;
    // Another console has taken this one's place (/v1/adopt): the same as being removed on a server.
    if (!ghDevice(s_cfg->device, &me)) { p->result = SS_ERR_AUTH; return; }
    while (s < end) {
        const char *nl = memchr(s, '\n', (size_t)(end - s)), *w = s + 1;
        uint64_t tid;
        char t[20];
        if (!nl) nl = end;
        if ((*s != '+' && *s != '-') || !ssWord(&w, nl, t, sizeof(t)) || !ssParseTid(t, strlen(t), &tid) || !ssIsGameTitle(tid)) { p->status = 400; return; }
        bool known = ghFind(tid, &g), on = *s == '+';
        bool named = ssWord(&w, nl, hex, sizeof(hex)) && ghFromHex(hex, name, sizeof(name)) && strcmp(name, "-") != 0 && strcmp(name, g.name) != 0;
        if (named && strcmp(g.name, "-") == 0) strcpy(g.name, name); else named = false;
        if (!known || g.selected != on || named) {
            g.selected = on;
            dirty = true;
            if (!ghPut(&g)) { p->status = 413; return; }
        }
        s = nl + 1;
    }
    if (!dirty) return;
    for (const char *l = NULL; (l = ghNext(&g_ghIndex, l));) if (ghGameParse(l, &g)) selected += g.selected;
    if (selected > SS_MAX_GAMES) { p->status = 400; return; }
    ghPlain(me.name, name, sizeof(name));
    snprintf(p->message, sizeof(p->message), "Chosen games, from %.100s", name);
    if (!ghChangeIndex(p)) p->status = 413;
}

static SsResult syncState(const SsReq *q, int *status)
{
    static GhGame g;
    static char line[400], dev[170];
    SyncCtx ctx = {q};
    SsResult r = ghEdit(planSync, &ctx, status);
    if (r != SS_OK || *status != 200) return r;
    for (const char *p = NULL; (p = ghNext(&g_ghIndex, p));) {
        char t[17];
        if (!ghGameParse(p, &g) || !g.selected) continue;
        ssFormatTid(g.tid, t);
        ghToHex(g.devName, dev, sizeof(dev));
        int n = snprintf(line, sizeof(line), "%s %lu %s %lu %s\n", t, (unsigned long)g.version, g.digest, (unsigned long)g.size, dev);
        if (!q->sink(q->ctx, line, (uint32_t)n)) return SS_ERR_IO;
    }
    return q->sink(q->ctx, "end\n", 4) ? SS_OK : SS_ERR_IO;
}

// ---- /v1/save ----

bool ghAddVersion(GhPlan *p, GhGame *g, const GhVersion *v)
{
    static GhVersion o, u;
    char t[17];
    uint32_t loose = 0;
    ssFormatTid(g->tid, t);
    g->version = v->version;
    g->file = v->file;
    g->size = v->size;
    g->created = v->created;
    g->saved = v->saved;
    strcpy(g->digest, v->digest);
    strcpy(g->dev, v->dev);
    strcpy(g->devName, v->devName);
    strcpy(g->design, v->design);
    if (!ghPut(g) || !ghPutVersion(v)) return false;
    // Drop the oldest unpinned ones. A restored version uses another one's package: it is only
    // deleted when no version uses it any more.
    for (const char *l = NULL; (l = ghNext(&g_ghHist, l));) {
        if (!ghVersionParse(l, &o) || o.pinned || ++loose <= KEEP_VERSIONS || p->count + 4 > GH_CHANGES) continue;
        const char *next = ghNext(&g_ghHist, l);
        uint32_t at = (uint32_t)(l - g_ghHist.text), n = next ? (uint32_t)(next - l) : g_ghHist.len - at;
        memmove(g_ghHist.text + at, g_ghHist.text + at + n, g_ghHist.len - at - n + 1);
        g_ghHist.len -= n;
        bool used = false;
        for (const char *k = NULL; (k = ghNext(&g_ghHist, k));) used |= ghVersionParse(k, &u) && u.file == o.file;
        if (!used) ghChange(p, "saves/%s/%05lu.sspk", t, (unsigned long)o.file)->del = true;
        l = NULL; // the lines have moved: start again from the beginning
        loose = 0;
    }
    if (!ghChangeIndex(p)) return false;
    GhChange *c = ghChange(p, "history/%s.txt", t);
    c->data = g_ghHist.text;
    c->len = g_ghHist.len;
    return true;
}

typedef struct { const SsReq *q; uint64_t tid; uint32_t parent, saved, now; char digest[65]; } SaveCtx;

static void planSave(void *ctx, GhPlan *p)
{
    static GhGame g;
    static GhVersion v;
    static char name[250], dev[80];
    const SaveCtx *s = ctx;
    GhDevice me;
    char t[17];
    if (!ghDevice(s_cfg->device, &me)) { p->result = SS_ERR_AUTH; return; }
    ghFind(s->tid, &g);
    // It was cut off last time, but it had arrived.
    if (p->tries && g.version == s->parent + 1 && strcmp(g.digest, s->digest) == 0 && strcmp(g.dev, s_cfg->device) == 0) return;
    if (g.version != s->parent) { p->status = 409; return; }
    p->result = ghLoadHistory(s->tid, g.version);
    if (p->result != SS_OK) return;
    memset(&v, 0, sizeof(v));
    v.version = v.file = s->parent + 1;
    v.size = s->q->len;
    v.created = g_ghDate;
    // The console's clock may say anything: what counts is how long ago it was saved.
    v.saved = s->saved ? g_ghDate - (s->now > s->saved ? s->now - s->saved : 0) : 0;
    strcpy(v.digest, s->digest);
    strcpy(v.dev, s_cfg->device);
    strcpy(v.devName, me.name);
    strcpy(v.design, me.design);
    me.seen = g_ghDate;
    if (!ghPutDevice(&me) || !ghAddVersion(p, &g, &v)) { p->status = 413; return; }
    ssFormatTid(s->tid, t);
    GhChange *c = ghChange(p, "saves/%s/%05lu.sspk", t, (unsigned long)v.file);
    c->file = s->q->file;
    c->data = s->q->text;
    c->len = s->q->len;
    c->digest = s->digest;
    ghPlain(g.name, name, sizeof(name));
    ghPlain(v.devName, dev, sizeof(dev));
    snprintf(p->message, sizeof(p->message), "%.110s, from %.60s", name[0] ? name : t, dev);
}

static uint32_t param(const char *path, const char *key)
{
    const char *p = strstr(path, key);
    return p ? (uint32_t)strtoul(p + strlen(key), NULL, 10) : 0;
}

static SsResult putSave(const SsReq *q, uint64_t tid, int *status)
{
    SaveCtx c = {.q = q, .tid = tid, .parent = param(q->path, "parent="), .saved = param(q->path, "saved="), .now = param(q->path, "now=")};
    char b[16];
    const char *d = strstr(q->path, "digest=");
    if (!d || strlen(d + 7) < 64) { *status = 400; return SS_OK; }
    snprintf(c.digest, sizeof(c.digest), "%.64s", d + 7);
    SsResult r = ghEdit(planSave, &c, status);
    if (r != SS_OK || *status != 200 || !q->sink) return r;
    snprintf(b, sizeof(b), "%lu\n", (unsigned long)c.parent + 1);
    return q->sink(q->ctx, b, (uint32_t)strlen(b)) ? SS_OK : SS_ERR_IO;
}

static SsResult getSave(const SsReq *q, uint64_t tid, uint32_t version, int *status)
{
    static GhGame g;
    static GhVersion v;
    char path[48], t[17];
    uint32_t file = 0;
    SsResult r = ghLoad(false);
    if (r != SS_OK) return r;
    if (ghFind(tid, &g) && g.version == version) file = g.file;
    else {
        r = ghLoadHistory(tid, g.version);
        if (r != SS_OK) return r;
        for (const char *l = NULL; (l = ghNext(&g_ghHist, l));) if (ghVersionParse(l, &v) && v.version == version) file = v.file;
    }
    if (!file) { *status = 404; return SS_OK; }
    ssFormatTid(tid, t);
    snprintf(path, sizeof(path), "saves/%s/%05lu.sspk", t, (unsigned long)file);
    return ghGet(path, q->sink, q->ctx, q->maxReply, status);
}

// ---- Entry point ----

SsResult ghHello(const SsConfig *cfg)
{
    if (!ghLoadTokens()) return SS_ERR_AUTH;
    ghUse(cfg);
    SsResult r = ghLoad(true);
    // A different index in the same place (the repository was deleted and created again): its
    // versions are not the ones this console knows.
    if (r == SS_OK && strncmp(g_ghIndex.text + 11, cfg->acct, 16) != 0) r = SS_ERR_AUTH;
    if (r == SS_OK && isRemoved(cfg->device)) {
        plLog("este equipo se ha quitado de la cuenta: se cierra su sesion");
        plDelete(SS_CONFIG_FILE); // first: nobody must use the next permission with the old identity
        ghSignOut();
        r = SS_ERR_AUTH;
    }
    return r;
}

__attribute__((weak)) SsResult ghAppRequest(const SsConfig *cfg, const SsReq *q, int *status)
{
    (void)cfg;
    (void)q;
    *status = 404;
    return SS_OK;
}

SsResult ghRequest(SsSession *s, const SsReq *q, int *status)
{
    uint64_t tid;
    s_cfg = s->cfg;
    *status = 0;
    if (strcmp(q->path, "/v1/sync") == 0) return syncState(q, status);
    if (strncmp(q->path, "/v1/save/", 9) == 0 && strlen(q->path) > 25 && ssParseTid(q->path + 9, 16, &tid)) {
        if (q->path[25] == '?') return putSave(q, tid, status);
        return getSave(q, tid, (uint32_t)strtoul(q->path + 26, NULL, 10), status);
    }
    return ghAppRequest(s->cfg, q, status);
}
