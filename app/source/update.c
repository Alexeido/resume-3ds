#include "update.h"
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include "github.h"
#include "http.h"
#include "net.h"
#include "savesync.h"
#include "sha256.h"

#define FILE_NEW "sdmc:" SS_DIR "/update.bin"
#define MAX_SIZE (32 * 1024 * 1024)
// "HEAD": the main branch. Through github.com, which still knows where it is if the repository changes its name.
#define LATEST   "/" APP_REPO "/raw/HEAD/metadata/3ds.txt"

char g_newVersion[16];
volatile u32 g_upDone;
static char s_self[256]; // the .3dsx that is running
static char s_release[48], s_hash[65]; // where g_newVersion is, and the SHA-256 its file has to have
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

typedef struct { char text[2048]; u32 len; } Text;
static bool toText(void *ctx, const void *d, u32 n)
{
    Text *t = ctx;
    if (t->len + n >= sizeof(t->text)) return false;
    memcpy(t->text + t->len, d, n);
    t->len += n;
    t->text[t->len] = '\0';
    return true;
}

static const char *myFile(void) { return fromLauncher() ? "Resume.3dsx" : "Resume.cia"; }

// metadata/3ds.txt: "version 0.5.7", "release v0.5.7" and, for each file, "<SHA-256>  <name>", as sha256sum writes it.
SsResult updateLook(int *status)
{
    static Text t;
    unsigned a[3] = {0}, b[3];
    char release[sizeof(s_release)] = "", hash[65] = "";
    bool known = false, newer = false;
    g_newVersion[0] = '\0';
    t.len = 0;
    SsResult r = follow(LATEST, sizeof(t.text) - 1, toText, &t, status);
    if (r != SS_OK || *status != 200) return r; // 404: nothing published
    for (char *l = strtok(t.text, "\r\n"); l; l = strtok(NULL, "\r\n")) {
        if (strncmp(l, "version ", 8) == 0) known = number(l + 8, a);
        else if (strncmp(l, "release ", 8) == 0) snprintf(release, sizeof(release), "%s", l + 8);
        else if (strlen(l) > 66 && strcmp(l + 66, myFile()) == 0) snprintf(hash, sizeof(hash), "%.64s", l);
    }
    if (!known || !number(VERSION, b)) return SS_ERR_PROTO;
    for (int i = 0; i < 3 && !newer && a[i] >= b[i]; i++) newer = a[i] > b[i];
    if (!newer) return SS_OK;
    if (!hash[0] || !release[0] || release[strspn(release, "0123456789abcdefghijklmnopqrstuvwxyz.-")]) return SS_ERR_PROTO;
    strcpy(s_release, release);
    strcpy(s_hash, hash);
    snprintf(g_newVersion, sizeof(g_newVersion), "%u.%u.%u", a[0], a[1], a[2]);
    return SS_OK;
}

// ---- Installing it ----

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
    static Out o;
    char path[160], got[65];
    u8 h[32];
    g_upDone = 0;
    o.f = fopen(FILE_NEW, "wb");
    if (!o.f) return SS_ERR_IO;
    sha256Init(&o.sha);
    snprintf(path, sizeof(path), "/" APP_REPO "/releases/download/%s/%s", s_release, myFile());
    SsResult r = follow(path, MAX_SIZE, toFile, &o, status);
    if (fclose(o.f) != 0 && r == SS_OK) r = SS_ERR_IO;
    if (r == SS_OK && *status == 200) {
        sha256Final(&o.sha, h);
        toHex(h, 32, got);
        if (strcmp(got, s_hash) != 0) r = SS_ERR_PROTO;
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
