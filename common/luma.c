#include "luma.h"
#include <stdio.h>
#include <string.h>
#include "github.h"
#include "luma_versions.h"
#include "net.h"
#include "plat.h"
#include "savesync.h"

#define DAY  86400u
#define WEEK (7 * DAY)
#define REPO "/repos/LumaTeam/Luma3DS/"

void lumaText(uint32_t v, char out[16])
{
    unsigned a = v >> 24, b = (v >> 16) & 0xFF, c = (v >> 8) & 0xFF;
    if (c) snprintf(out, 16, "%u.%u.%u", a, b, c);
    else snprintf(out, 16, "%u.%u", a, b);
}

// ---- What GitHub says ----
//
// Git gives each folder a hash that only depends on what is in it. If the one of sysmodules/pm hasn't changed, Luma's
// pm is still the one that ours is built from. Anybody can ask, so it isn't told who does.

static SsResult ask(const char *path, void (*on)(GhJson *, const char *, const char *), void *ctx, int *status)
{
    static GhJson j;
    GhCall c = {.method = "GET", .path = path, .accept = "application/vnd.github+json", .anon = true, .maxReply = 131072, .sink = ghJson, .ctx = &j};
    memset(&j, 0, sizeof(j));
    j.on = on;
    j.ctx = ctx;
    netClose(); // it may be connected to the user's server
    SsResult r = ghCall(&c, status);
    netClose();
    if (r != SS_OK || *status == 200 || *status == 404) return r;
    return *status >= 500 ? SS_ERR_NET : SS_ERR_SERVER; // too many questions from this network, most likely
}

typedef struct { bool pm; char hash[41]; } PmFolder;
static void onFolder(GhJson *j, const char *key, const char *value)
{
    PmFolder *f = j->ctx;
    if (strcmp(key, "name") == 0) f->pm = strcmp(value, "pm") == 0;
    if (strcmp(key, "sha") == 0 && f->pm && !f->hash[0]) snprintf(f->hash, sizeof(f->hash), "%s", value);
}

SsResult lumaAsk(uint32_t v, bool *same, int *status)
{
    char path[100], text[16];
    PmFolder f = {0};
    *same = false;
    lumaText(v, text);
    snprintf(path, sizeof(path), REPO "contents/sysmodules?ref=v%s", text);
    SsResult r = ask(path, onFolder, &f, status);
    if (r != SS_OK || *status == 404) return r; // 404: that version isn't there
    if (!f.hash[0]) return SS_ERR_PROTO;
    *same = strcmp(f.hash, LUMA_NEWEST_TREE) == 0;
    return SS_OK;
}

static void onRelease(GhJson *j, const char *key, const char *value)
{
    if (j->depth == 1 && strcmp(key, "tag_name") == 0) snprintf(j->ctx, 16, "%s", value);
}

static SsResult askLatest(uint32_t *v)
{
    char tag[16] = "";
    int status;
    SsResult r = ask(REPO "releases/latest", onRelease, tag, &status);
    if (r != SS_OK) return r;
    *v = 0;
    const char *p = tag;
    for (int i = 0; i < 3 && *p == (i ? '.' : 'v'); i++) { // by hand: sscanf would take 30 KB of the module's memory
        uint32_t n = 0;
        while (*++p >= '0' && *p <= '9' && n < 256) n = n * 10 + (uint32_t)(*p - '0');
        if (n > 255) return SS_ERR_PROTO;
        *v |= n << (24 - 8 * i);
    }
    return *v && !*p ? SS_OK : SS_ERR_PROTO;
}

// ---- The ones that work ----
//
// A list, because the next Luma is approved while the console is still running this one, which may be there too.

static uint32_t s_ok[LUMA_ALSO_MAX][2];

static uint32_t readWords(const char *path, uint32_t *out, uint32_t max)
{
    PlFile f;
    uint32_t size = 0;
    if (!plOpenRead(path, &f, &size)) return 0;
    if (size > max * 4) size = max * 4;
    bool ok = size && plRead(f, 0, out, size);
    plClose(f);
    return ok ? size / 4 : 0;
}

static bool writeWords(const char *path, const uint32_t *data, uint32_t n)
{
    static const char tmp[] = SS_DIR "/luma.tmp";
    PlFile f;
    if (!plOpenWrite(tmp, &f)) return false;
    bool ok = plWrite(f, 0, data, n * 4);
    return plClose(f) && ok && plRename(tmp, path);
}

static uint32_t readOk(void) { return readWords(LUMA_ALSO_FILE, s_ok[0], LUMA_ALSO_MAX * 2) / 2; }

bool lumaApproved(uint32_t v)
{
    uint32_t n = v > LUMA_NEWEST ? readOk() : 0;
    for (uint32_t i = 0; i < n; i++) if (s_ok[i][0] == LUMA_NEWEST_PM && s_ok[i][1] == v) return true;
    return false;
}

bool lumaApprove(uint32_t v)
{
    if (v <= LUMA_NEWEST || lumaApproved(v)) return v > LUMA_NEWEST;
    uint32_t n = readOk();
    if (n == LUMA_ALSO_MAX) memmove(s_ok[0], s_ok[1], --n * sizeof(s_ok[0])); // the oldest one goes
    s_ok[n][0] = LUMA_NEWEST_PM;
    s_ok[n][1] = v;
    return writeWords(LUMA_ALSO_FILE, s_ok[0], (n + 1) * 2);
}

uint32_t lumaLast(void)
{
    uint32_t last = LUMA_NEWEST, n = readOk();
    for (uint32_t i = 0; i < n; i++) if (s_ok[i][0] == LUMA_NEWEST_PM && s_ok[i][1] > last) last = s_ok[i][1];
    return last;
}

// ---- Before the user updates ----
//
// pm runs before there is any Wi-Fi, so it can't ask. But if a new Luma is looked at as soon as it is out, by the time
// the user installs it pm already knows that it works; and if it doesn't, they are told while they can still wait.

void lumaWatch(void)
{
    static struct { uint32_t next, told; } s; // when to look again, and the last one the user was told about
    static bool loaded;
    uint32_t now = plNow(), v = 0;
    bool same, tell = false;
    int status;
    if (!loaded && readWords(LUMA_WEEK_FILE, &s.next, 2) != 2) s.next = s.told = 0;
    loaded = true;
    if (now < s.next && s.next - now <= WEEK) return; // further away than that: the clock has been changed
    SsResult r = plNetUp() ? askLatest(&v) : SS_OFFLINE;
    if (r == SS_OK && v > LUMA_NEWEST && v != s.told && !lumaApproved(v)) {
        r = lumaAsk(v, &same, &status);
        if (r == SS_OK && same && !lumaApprove(v)) r = SS_ERR_IO;
        tell = r == SS_OK && !same;
        if (r == SS_OK) plLog("Luma nueva: %08lX, %s", (unsigned long)v, same ? "sirve" : "no sirve");
    }
    plNetDown();
    if (r == SS_CANCELLED || r == SS_OFFLINE) return; // in the next pass
    s.next = now + (r == SS_OK ? WEEK : DAY);
    if (tell) s.told = v;
    // If it can't be written down, better not to say it: it would come back on every boot.
    if (writeWords(LUMA_WEEK_FILE, &s.next, 2) && tell) plNews(v, PL_NEWS_LUMA);
}
