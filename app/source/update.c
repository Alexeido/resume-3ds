#include "update.h"
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "github.h"
#include "http.h"
#include "luma_versions.h"
#include "net.h"
#include "savesync.h"
#include "sha256.h"

#define FILE_NEW "sdmc:" SS_DIR "/update.bin"
#define MAX_SIZE (32 * 1024 * 1024)
#define LATEST   "/" APP_REPO "/releases/latest/download/SHA256SUMS.txt"

char g_newVersion[16];
volatile u32 g_upDone;
static char s_self[256]; // the .3dsx that is running
static bool s_ready;     // FILE_NEW is checked and is waiting for updateFinish

typedef bool (*Sink)(void *ctx, const void *data, u32 len);

#ifdef SS_EMU // the emulator opens it without a launcher; with cia.txt, as if it were installed
static bool fromLauncher(void) { return access("sdmc:/cia.txt", F_OK) != 0; }
#define SELF(self) "sdmc:/3ds/Resume.3dsx"
#else
static bool fromLauncher(void) { return envIsHomebrew(); }
#define SELF(self) self
#endif

void updateInit(const char *arg)
{
    const char *self = SELF(arg);
    (void)arg;
    if (fromLauncher() && self && strncmp(self, "sdmc:/", 6) == 0 && strlen(self) > 11 && strlen(self) < sizeof(s_self)) strcpy(s_self, self);
}

bool updatePossible(void) { return !fromLauncher() || s_self[0]; }
bool updateRestarts(void) { return !fromLauncher(); }

// ---- Downloads ----
//
// GitHub answers with where the file is: first at the version's address and then at another
// site. Always checking the certificate, and never on to anything that isn't https.

static SsResult get(const char *url, char *to, u32 max, Sink sink, void *ctx, int *status)
{
    static char req[HTTP_TO_MAX + 200];
    char host[80];
    Head h;
    const void *data;
    u32 got, total = 0;
    if (strncmp(url, "https://", 8) != 0) return SS_ERR_PROTO;
    url += 8;
    size_t n = strcspn(url, "/");
    if (n >= sizeof(host) || !url[n]) return SS_ERR_PROTO;
    memcpy(host, url, n);
    host[n] = '\0';
    int len = snprintf(req, sizeof(req), "GET %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: " SS_AGENT "\r\nAccept: */*\r\nConnection: close\r\n\r\n", url + n, host);
    if (len >= (int)sizeof(req)) return SS_ERR_PROTO;
    bool fake = g_ghKind == NET_PLAIN; // the tests' GitHub, which is also every other site
    SsResult r = netOpen(fake ? g_ghWeb : host, fake ? g_ghPort : 443, g_ghKind);
    if (r == SS_OK) r = netSend(req, (u32)len);
    if (r == SS_OK) r = netFlush();
    to[0] = '\0';
    g_httpTo = to;
    if (r == SS_OK) r = httpHead(&h);
    g_httpTo = NULL;
    if (r == SS_OK) *status = h.status;
    while (r == SS_OK && h.status == 200) {
        r = httpBody(&data, &got);
        if (r != SS_OK || got == 0) break;
        total += got;
        if (total > max) r = SS_ERR_PROTO;
        else if (!sink(ctx, data, got)) r = SS_ERR_IO;
    }
    netClose();
    return r;
}

static SsResult follow(const char *path, u32 max, Sink sink, void *ctx, int *status)
{
    static char url[HTTP_TO_MAX], to[HTTP_TO_MAX];
    snprintf(url, sizeof(url), "https://github.com%s", path);
    for (int hops = 0; hops < 5; hops++) {
        SsResult r = get(url, to, max, sink, ctx, status);
        if (r != SS_OK || *status < 300 || *status >= 400) return r;
        strcpy(url, to);
    }
    return SS_ERR_PROTO;
}

// ---- Is there a new one? ----

static bool number(const char *s, unsigned v[3]) { return sscanf(s, "%3u.%3u.%3u", &v[0], &v[1], &v[2]) == 3; }

// "/releases/latest/..." leads to "/releases/download/v0.3.0/...": it is enough to look at where it goes.
SsResult updateLook(int *status)
{
    static char url[HTTP_TO_MAX], to[HTTP_TO_MAX];
    unsigned a[3], b[3];
    g_newVersion[0] = '\0';
    strcpy(url, "https://github.com" LATEST);
    for (int hops = 0; hops < 3; hops++) {
        SsResult r = get(url, to, 0, NULL, NULL, status);
        if (r != SS_OK) return r;
        if (*status < 300 || *status >= 400) return SS_OK; // 404: nothing published
        const char *v = strstr(to, "/releases/download/v");
        if (v && number(v + 20, a) && number(VERSION, b)) {
            *status = 200;
            for (int i = 0; i < 3; i++) {
                if (a[i] < b[i]) break;
                if (a[i] > b[i]) { snprintf(g_newVersion, sizeof(g_newVersion), "%u.%u.%u", a[0], a[1], a[2]); break; }
            }
            return SS_OK;
        }
        strcpy(url, to); // the repository has changed its name
    }
    return SS_OK;
}

// ---- Would our pm work with a newer Luma? ----
//
// Git gives each folder a hash that only depends on what is in it. If the one of sysmodules/pm hasn't changed, Luma's
// pm is still the one that ours is built from.

typedef struct { bool pm; char hash[41]; } PmFolder;
static void onFolder(GhJson *j, const char *key, const char *value)
{
    PmFolder *f = j->ctx;
    if (strcmp(key, "name") == 0) f->pm = strcmp(value, "pm") == 0;
    if (strcmp(key, "sha") == 0 && f->pm && !f->hash[0]) snprintf(f->hash, sizeof(f->hash), "%s", value);
}

static bool toJson(void *ctx, const void *d, u32 n) { return ghJson(ctx, d, n); }

SsResult updateLuma(const char *version, u32 *same, int *status)
{
    static char to[HTTP_TO_MAX];
    static GhJson j;
    char url[120];
    PmFolder f = {0};
    *same = 0;
    memset(&j, 0, sizeof(j));
    j.on = onFolder;
    j.ctx = &f;
    snprintf(url, sizeof(url), "https://api.github.com/repos/LumaTeam/Luma3DS/contents/sysmodules?ref=v%s", version);
    SsResult r = get(url, to, 65536, toJson, &j, status);
    if (r != SS_OK || *status == 404) return r; // 404: that version isn't there
    if (*status != 200) return SS_ERR_SERVER;   // too many questions from this network, most likely
    if (!f.hash[0]) return SS_ERR_PROTO;
    *same = strcmp(f.hash, LUMA_NEWEST_TREE) == 0;
    return SS_OK;
}

// ---- Installing it ----

typedef struct { char text[2048]; u32 len; } Sums;
static bool toSums(void *ctx, const void *d, u32 n)
{
    Sums *s = ctx;
    if (s->len + n >= sizeof(s->text)) return false;
    memcpy(s->text + s->len, d, n);
    s->len += n;
    s->text[s->len] = '\0';
    return true;
}

typedef struct { FILE *f; Sha256 sha; } Out;
static bool toFile(void *ctx, const void *d, u32 n)
{
    Out *o = ctx;
    sha256Update(&o->sha, d, n);
    g_upDone += n;
    return fwrite(d, 1, n, o->f) == n;
}

static bool installCia(void)
{
    enum { CHUNK = 64 * 1024 };
    Handle cia;
    u8 *b = malloc(CHUNK);
    FILE *f = fopen(FILE_NEW, "rb");
    bool ok = b && f && R_SUCCEEDED(AM_StartCiaInstall(MEDIATYPE_SD, &cia));
    if (ok) {
        u64 at = 0;
        size_t n;
        while (ok && (n = fread(b, 1, CHUNK, f)) > 0) {
            u32 put = 0;
            ok = R_SUCCEEDED(FSFILE_Write(cia, &put, at, b, n, FS_WRITE_FLUSH)) && put == n;
            at += n;
        }
        ok = ok && !ferror(f);
        // Until it is finished, the version that was there is still the good one.
        if (ok) ok = R_SUCCEEDED(AM_FinishCiaInstall(cia)); else AM_CancelCIAInstall(cia);
    }
    if (f) fclose(f);
    free(b);
    return ok;
}

SsResult updateGet(int *status)
{
    static Sums sums;
    static Out o;
    char path[128], want[65] = "", got[65];
    u8 h[32];
    const char *file = fromLauncher() ? "Resume.3dsx" : "Resume.cia";
    g_upDone = 0;
    sums.len = 0;
    snprintf(path, sizeof(path), "/" APP_REPO "/releases/download/v%s/SHA256SUMS.txt", g_newVersion);
    SsResult r = follow(path, sizeof(sums.text) - 1, toSums, &sums, status);
    if (r != SS_OK || *status != 200) return r;
    for (char *l = strtok(sums.text, "\n"); l; l = strtok(NULL, "\n")) // "<64 digits>  <file>"
        if (strlen(l) > 66 && strcmp(l + 66, file) == 0) snprintf(want, sizeof(want), "%.64s", l);
    if (!want[0]) return SS_ERR_PROTO;

    o.f = fopen(FILE_NEW, "wb");
    if (!o.f) return SS_ERR_IO;
    sha256Init(&o.sha);
    snprintf(path, sizeof(path), "/" APP_REPO "/releases/download/v%s/%s", g_newVersion, file);
    r = follow(path, MAX_SIZE, toFile, &o, status);
    if (fclose(o.f) != 0 && r == SS_OK) r = SS_ERR_IO;
    if (r == SS_OK && *status == 200) {
        sha256Final(&o.sha, h);
        toHex(h, 32, got);
        if (strcmp(got, want) != 0) r = SS_ERR_PROTO;
        else if (fromLauncher()) { s_ready = true; return SS_OK; }
        else if (!installCia()) *status = 500;
    }
    remove(FILE_NEW);
    return r;
}

// The one that is running can't be overwritten until its romfs is closed. If the power goes off
// halfway, the previous one is still there as "Resume.old.3dsx", which can be opened too.
void updateFinish(void)
{
    char old[sizeof(s_self) + 12];
    if (!s_ready) return;
    snprintf(old, sizeof(old), "%.*s.old.3dsx", (int)strlen(s_self) - 5, s_self);
    remove(old);
    rename(s_self, old);
    if (rename(FILE_NEW, s_self) == 0) remove(old);
    else { rename(old, s_self); remove(FILE_NEW); }
}
