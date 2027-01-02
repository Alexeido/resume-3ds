// The engine (common/) as Rust sees it: plain types only, so no C struct has to be described twice.
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "engine.h"
#include "folder.h"
#include "github.h"
#include "pack.h"
#include "report.h"
#include "sha256.h"


void rs_log(const char *line);
void plLog(const char *fmt, ...)
{
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    rs_log(line);
}

// The tests' GitHub. Only called by programs built for them.
void rs_fake_github(const char *port)
{
    g_ghApi = g_ghWeb = "127.0.0.1";
    g_ghPort = (uint16_t)atoi(port);
    g_ghKind = NET_PLAIN;
}

int rs_sync(uint64_t only, int *pending)
{
    bool p = false;
    SsResult r = ssSync(only, &p);
    *pending = p;
    return r;
}

int rs_live(uint64_t tid, int *what)
{
    SsLive w;
    SsResult r = ssLive(tid, false, &w);
    *what = (int)w;
    return r;
}

int rs_official(uint64_t tid) { return ssIsOfficial(tid); }
const char *rs_folder(uint64_t tid) { const SsFolder *f = ssFolder(tid); return f ? f->root : NULL; }

// ---- Who this computer is ----

static SsConfig s_cfg;
static SsSession s_ses;

int rs_config(const char *text, size_t len, char repo[141], char host[80], char device[17], char acct[17])
{
    if (!ssConfigParse(&s_cfg, text, len)) return 0;
    strcpy(repo, s_cfg.repo);
    ssFormatAddress(&s_cfg, host, 80);
    strcpy(device, s_cfg.device);
    strcpy(acct, s_cfg.acct);
    return 1;
}
size_t rs_config_text(char *out, size_t cap) { return ssConfigFormat(&s_cfg, out, cap); }
void rs_config_forget(void) { memset(&s_cfg, 0, sizeof(s_cfg)); ghForget(); }

// ---- What the engine doesn't ask for by itself ----

int rs_hello(void) { return ssHello(&s_ses, &s_cfg); }
void rs_close(void) { ssClose(); }

int rs_ask(const char *method, const char *path, const void *body, uint32_t len, uint32_t max, SsSink sink, void *ctx, int *status)
{
    SsReq q = {.method = method, .path = path, .text = body ? body : "", .len = len, .maxReply = max, .sink = sink, .ctx = ctx};
    if (!s_ses.cfg) return SS_NOT_PAIRED; // cancelled before saying hello
    return ssRequest(&s_ses, &q, status);
}

int rs_state(const char *text, size_t len, uint32_t *base, uint32_t *remote, uint32_t *backups)
{
    SsGameState g;
    ssStateParse(&g, s_cfg.acct[0] ? s_cfg.acct : NULL, text, len);
    *base = g.base;
    *remote = g.remote;
    *backups = g.backups;
    return g.status;
}

// ---- Signing in ----

static GhLogin s_login;
int rs_login_start(const char *client, const char *scope, char user[16], uint32_t *interval, uint32_t *expires)
{
    SsResult r = ghLoginStart(client, scope, &s_login);
    strcpy(user, r == SS_OK ? s_login.user : "");
    *interval = s_login.interval;
    *expires = s_login.expires;
    return r;
}
int rs_login_poll(int *answer, uint32_t *interval)
{
    GhAnswer a = GH_WAIT;
    SsResult r = ghLoginPoll(&s_login, &a);
    if (r == SS_OK && a == GH_YES && !ghSaveTokens()) r = SS_ERR_IO; // rs_join reads them back
    *answer = a;
    *interval = s_login.interval;
    return r;
}

// The account's repository, created if missing, and this computer in it.
int rs_join(const char *prefer, const char *name, int *status)
{
    GhRepo repo;
    SsConfig old = s_cfg;
    if (!ghLoadTokens()) return SS_ERR_AUTH;
    SsResult r = ghAuto(prefer, &repo, status);
    if (r != SS_OK || *status != 200) return r;
    r = ghJoin(&repo, name, old.repo[0] ? &old : NULL, &s_cfg);
    if (r != SS_OK) s_cfg = old;
    return r;
}
int rs_pair(const char *address, const char *code, const char *name)
{
    SsConfig c;
    SsResult r = ssPair(address, code, name, &c);
    if (r == SS_OK) s_cfg = c;
    return r;
}

// ---- Packages, by hand ----

int rs_pack(uint64_t tid, const char *out) { PackInfo i; return packCreate(tid, out, &i); }
int rs_pack_check(uint64_t tid, const char *path) { PackInfo i; return packCheck(tid, path, &i); }
void rs_hmac(const void *key, size_t klen, const void *data, size_t len, uint8_t out[32]) { hmacSha256(key, klen, data, len, out); }
void rs_sha256(const void *data, size_t len, uint8_t out[32]) { Sha256 c; sha256Init(&c); sha256Update(&c, data, len); sha256Final(&c, out); }
int rs_put(uint64_t tid, const char *pack) { return ssPut(tid, pack); }
int rs_report(const char *about, int *status, uint32_t *number) { return reportSend(&s_cfg, about, NULL, status, number); }
