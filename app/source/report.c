#include "report.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "github.h"
#include "plat.h"
#include "savesync.h"

#define ISSUES   "/repos/" APP_REPO "/issues"
#define LOG_MAX  40000 // GitHub takes 65536 characters in all
#define NET_MAX  12000
#define STEP_MAX 4000

static char s_raw[LOG_MAX + 1], s_out[160 * 1024];
static uint32_t s_len;
static const SsConfig *s_who;

// ---- JSON text ----

static void raw(const char *s)
{
    size_t n = strlen(s);
    if (n >= sizeof(s_out) - s_len) return;
    memcpy(s_out + s_len, s, n + 1);
    s_len += n;
}

// Bytes of the character at p; 0 if it is not UTF-8, and GitHub would reject everything.
static int charLen(const unsigned char *p)
{
    int n = *p < 0x80 ? 1 : *p >= 0xC2 && *p < 0xE0 ? 2 : (*p & 0xF0) == 0xE0 ? 3 : *p >= 0xF0 && *p < 0xF5 ? 4 : 0;
    for (int i = 1; i < n; i++) if ((p[i] & 0xC0) != 0x80) return 0;
    if ((*p == 0xE0 && p[1] < 0xA0) || (*p == 0xED && p[1] > 0x9F) || (*p == 0xF0 && p[1] < 0x90) || (*p == 0xF4 && p[1] > 0x8F)) return 0;
    return n;
}

// What must not be seen by everybody: how much of the text at p it takes, and `keep`, how much of that is only its label.
static size_t secret(const char *p, size_t *keep)
{
    static const char *const tokens[] = {"gho_", "ghu_", "ghr_", "ghp_", "ghs_", "github_pat_"};
    static const char ip[] = "| ip ", server[] = "| servidor ";
    size_t n;
    *keep = 0;
    if ((n = strlen(s_who->host)) > 3 && strncmp(p, s_who->host, n) == 0) return n;
    if ((n = strlen(s_who->repo)) > 0 && strncmp(p, s_who->repo, n) == 0) return n;
    for (size_t i = 0; i < sizeof(tokens) / sizeof(*tokens); i++)
        if (strncmp(p, tokens[i], strlen(tokens[i])) == 0)
            return strspn(p, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_");
    // red.txt: "| ip XXXXXXXX | servidor ADDRESS:PORT tls 1", also of servers used before.
    if (strncmp(p, ip, *keep = sizeof(ip) - 1) == 0 || strncmp(p, server, *keep = sizeof(server) - 1) == 0) return *keep + strcspn(p + *keep, " \n");
    return *keep = 0;
}

static void text(const char *s)
{
    for (const char *p = s; *p && s_len + 16 < sizeof(s_out);) {
        size_t keep, n = secret(p, &keep);
        if (n) {
            memcpy(s_out + s_len, p, keep);
            memcpy(s_out + s_len + keep, "***", 3);
            s_len += keep + 3;
            p += n;
            continue;
        }
        n = (size_t)charLen((const unsigned char *)p);
        if (*p == '\n') { s_out[s_len++] = '\\'; s_out[s_len++] = 'n'; }
        else if (*p == '"' || *p == '\\') { s_out[s_len++] = '\\'; s_out[s_len++] = *p; }
        else if (*p == '`') s_out[s_len++] = '\''; // it would close the block
        else if (n == 0 || (unsigned char)*p < ' ' || *p == 0x7F) s_out[s_len++] = n ? ' ' : '?';
        else { memcpy(s_out + s_len, p, n); s_len += n; }
        p += n ? n : 1;
    }
    s_out[s_len] = '\0';
}

// ---- Files ----

// The end of the file, from the beginning of a line. Returns how much it is.
static uint32_t tail(const char *path, uint32_t max)
{
    PlFile f;
    uint32_t size;
    s_raw[0] = '\0';
    if (max == 0 || !plOpenRead(path, &f, &size)) return 0;
    uint32_t n = size > max ? max : size;
    if (!plRead(f, size - n, s_raw, n)) n = 0;
    plClose(f);
    s_raw[n] = '\0';
    for (uint32_t i = 0; i < n; i++) if (!s_raw[i]) s_raw[i] = ' '; // a power cut may leave zeros
    char *nl = size > n ? strchr(s_raw, '\n') : NULL;
    if (nl) memmove(s_raw, nl + 1, strlen(nl + 1) + 1);
    return (uint32_t)strlen(s_raw);
}

static void add(const char *path, uint32_t max)
{
    if (!tail(path, max)) return;
    raw("\\n\\n**");
    raw(strrchr(path, '/') + 1);
    raw("**\\n```text\\n");
    text(s_raw);
    raw("\\n```");
}

// ---- Sending it ----

static void onNumber(GhJson *j, const char *key, const char *value)
{
    if (j->depth == 1 && strcmp(key, "number") == 0) *(uint32_t *)j->ctx = strtoul(value, NULL, 10);
}

static SsResult post(const char *path, int *status, uint32_t *number)
{
    static GhJson j;
    memset(&j, 0, sizeof(j));
    j.on = onNumber;
    j.ctx = number;
    // Only once: if the connection drops it may have arrived, and it would be there twice.
    GhCall c = {.method = "POST", .path = path, .accept = "application/vnd.github+json", .once = true, .body = s_out, .len = s_len,
                .maxReply = 1u << 20, .sink = ghJson, .ctx = &j};
    return ghCall(&c, status);
}

SsResult reportSend(const SsConfig *cfg, const char *about, const char *plugins, int *status, uint32_t *number)
{
    char path[160], note[96];
    PlFile f;
    uint32_t ignored = 0;
    *number = 0;
    if (!ghLoadTokens()) return SS_ERR_AUTH;
    ghUse(cfg);
    s_who = cfg;
    s_len = 0;
    raw("{\"body\":\"**");
    text(about);
    raw("**\\n\\nSent from the ");
    raw(plugins ? "console. Luma plugins: " : "PC");
    if (plugins) text(plugins);
    raw(".");
    uint32_t have = tail(SS_LOG_FILE, LOG_MAX);
    if (have < LOG_MAX / 2) add(SS_LOG_OLD, LOG_MAX / 2 - have); // the log has just started again
    add(SS_LOG_FILE, LOG_MAX);
    add(SS_DIR "/red.txt", NET_MAX);
    add(SS_DIR "/modulo.txt", STEP_MAX);
    raw("\"");
    uint32_t end = s_len;

    // The same version on the same console keeps using its issue, instead of opening one each time.
    if (tail(SS_REPORT_FILE, 90) && (*number = strtoul(s_raw, NULL, 10)) && strchr(s_raw, ' ') && strcmp(strchr(s_raw, ' ') + 1, about) == 0) {
        raw("}");
        snprintf(path, sizeof(path), ISSUES "/%lu/comments", (unsigned long)*number);
        SsResult r = post(path, status, &ignored);
        if (r != SS_OK || *status == 201) return r;
    }
    s_len = end;
    *number = 0;
    raw(",\"title\":\"Report: ");
    text(about);
    raw("\"}");
    SsResult r = post(ISSUES, status, number);
    if (r != SS_OK || *status != 201) return r;
    if (!*number) return SS_ERR_PROTO;
    int n = snprintf(note, sizeof(note), "%lu %s", (unsigned long)*number, about);
    if (n < (int)sizeof(note) && plOpenWrite(SS_REPORT_FILE, &f)) { plWrite(f, 0, note, (uint32_t)n); plClose(f); }
    return SS_OK;
}
