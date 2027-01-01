#include "proto.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "github.h"
#include "http.h"
#include "net.h"
#include "pack.h"
#include "sha256.h"

volatile uint32_t g_ssMoved;

#define LAN_PORT 8380

// ---- Text ----

static size_t token(const char **p, const char *end, char *out, size_t cap)
{
    size_t n = 0;
    while (*p < end && (**p == ' ' || **p == '\n' || **p == '\r')) (*p)++;
    while (*p < end && **p != ' ' && **p != '\n' && **p != '\r') {
        if (n + 1 >= cap) return 0;
        out[n++] = *(*p)++;
    }
    out[n] = '\0';
    return n;
}

static bool parsePort(const char *s, uint16_t *port)
{
    char *end;
    unsigned long v = strtoul(s, &end, 10);
    if (*s < '0' || *s > '9' || *end || v == 0 || v > 65535) return false;
    *port = (uint16_t)v;
    return true;
}

static bool isId(const char *s, size_t n)
{
    if (strlen(s) != n) return false;
    return strspn(s, "0123456789abcdef") == n;
}

static bool isLan(const char *host)
{
    size_t n = strlen(host);
    if (strspn(host, "0123456789.") == n || !strchr(host, '.')) return true;
    static const char *const ends[] = {".local", ".lan", ".home", ".internal"};
    for (int i = 0; i < 4; i++) {
        size_t k = strlen(ends[i]);
        if (n > k && strcasecmp(host + n - k, ends[i]) == 0) return true;
    }
    return false;
}

bool ssParseAddress(const char *text, SsConfig *c)
{
    char tmp[96];
    size_t n = 0;
    int scheme = -1;
    while (*text == ' ') text++;
    if (strncasecmp(text, "http://", 7) == 0) { scheme = 0; text += 7; }
    else if (strncasecmp(text, "https://", 8) == 0) { scheme = 1; text += 8; }
    for (; *text && *text != '/'; text++) {
        if (*text == ' ') continue;
        if (n + 1 >= sizeof(tmp) || !strchr("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.-_:", *text)) return false;
        tmp[n++] = *text;
    }
    tmp[n] = '\0';
    char *colon = strchr(tmp, ':');
    if (colon) *colon = '\0';
    if (tmp[0] == '\0' || strlen(tmp) >= sizeof(c->host)) return false;
    c->tls = scheme < 0 ? !isLan(tmp) : scheme == 1;
    c->port = c->tls ? 443 : isLan(tmp) ? LAN_PORT : 80;
    if (colon && !parsePort(colon + 1, &c->port)) return false;
    if (scheme < 0 && colon) c->tls = c->port == 443;
    strcpy(c->host, tmp);
    return true;
}

void ssFormatAddress(const SsConfig *c, char *out, size_t cap)
{
    if (c->repo[0]) { snprintf(out, cap, "github.com/%s", c->repo); return; }
    char port[8] = "";
    if (c->port != (c->tls ? 443 : isLan(c->host) ? LAN_PORT : 80)) snprintf(port, sizeof(port), ":%u", c->port);
    snprintf(out, cap, "%s%s%s", c->tls != !isLan(c->host) || (port[0] && c->tls) ? (c->tls ? "https://" : "http://") : "",
             c->host, port);
}

bool ssConfigParse(SsConfig *c, const char *text, size_t len)
{
    char w[8], key[65];
    const char *p = text, *end = text + len;
    c->repo[0] = c->branch[0] = '\0';
    if (!token(&p, end, w, sizeof(w))) return false;
    if (strcmp(w, "GH1") == 0) {
        strcpy(c->host, "api.github.com"); // only for display
        c->port = 443;
        c->tls = true;
        memset(c->key, 0, 32);
        if (token(&p, end, c->repo, sizeof(c->repo)) && token(&p, end, c->branch, sizeof(c->branch)) &&
            token(&p, end, c->device, sizeof(c->device)) && isId(c->device, 16) &&
            token(&p, end, c->acct, sizeof(c->acct)) && isId(c->acct, 16)) return true;
        c->repo[0] = '\0';
        return false;
    }
    if (strcmp(w, "SS1") != 0 || !token(&p, end, w, sizeof(w))) return false;
    c->tls = strcmp(w, "https") == 0;
    if (!c->tls && strcmp(w, "http") != 0) return false;
    return token(&p, end, c->host, sizeof(c->host)) && token(&p, end, w, sizeof(w)) && parsePort(w, &c->port) &&
           token(&p, end, c->device, sizeof(c->device)) && isId(c->device, 16) &&
           token(&p, end, c->acct, sizeof(c->acct)) && isId(c->acct, 16) &&
           token(&p, end, key, sizeof(key)) == 64 && fromHex(key, c->key, 32);
}

size_t ssConfigFormat(const SsConfig *c, char *out, size_t cap)
{
    char key[65];
    int n;
    toHex(c->key, 32, key);
    if (c->repo[0]) n = snprintf(out, cap, "GH1 %s %s %s %s\n", c->repo, c->branch, c->device, c->acct);
    else n = snprintf(out, cap, "SS1 %s %s %u %s %s %s\n", c->tls ? "https" : "http", c->host, c->port, c->device, c->acct, key);
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

const char *ssResultText(SsResult r)
{
    switch (r) {
    case SS_OK: return "correcto";
    case SS_NOT_PAIRED: return "falta emparejar con un servidor";
    case SS_OFFLINE: return "sin conexión wifi";
    case SS_ERR_NET: return "el servidor no responde";
    case SS_ERR_AUTH: return "ya no se reconoce esta consola: conéctala otra vez en Ajustes, Servidor";
    case SS_ERR_PROTO: return "respuesta no válida del servidor";
    case SS_ERR_IO: return "error al leer o escribir en la SD";
    case SS_ERR_SERVER: return "el servidor rechazó la petición";
    case SS_CANCELLED: return "interrumpido, se reintentará";
    case SS_ERR_SAVE: return "no se pudo leer o escribir una partida";
    case SS_ERR_REDIRECT: return "esa dirección redirige a otra (prueba con https:// delante; si usas Cloudflare Access, desactívalo)";
    }
    return "?";
}

// ---- Signed requests ----

// A response without our signature wasn't written by the server (or it doesn't know us).
static SsResult unsignedStatus(int status)
{
    if (status == 401) return SS_ERR_AUTH;
    if (status >= 300 && status < 400) return SS_ERR_REDIRECT;
    if (status >= 500) return SS_ERR_NET; // e.g. Cloudflare with the tunnel down
    return SS_ERR_PROTO;
}

static void macHex(const uint8_t *key, size_t keyLen, const char *text, char out[65])
{
    uint8_t m[32];
    hmacSha256(key, keyLen, text, strlen(text), m);
    toHex(m, 32, out);
}

static bool sameHex(const char *a, const char *b)
{
    return strlen(a) == 64 && strlen(b) == 64 && equalConstTime((const uint8_t *)a, (const uint8_t *)b, 64);
}

static void hostHeader(const SsConfig *c, char *out, size_t cap)
{
    if (c->port == (c->tls ? 443 : 80)) snprintf(out, cap, "%s", c->host);
    else snprintf(out, cap, "%s:%u", c->host, c->port);
}

void ssClose(void) { netClose(); }

static SsResult attempt(SsSession *s, const SsReq *q, int *status, bool *answered)
{
    static char msg[512], req[1024];
    uint8_t sha[32];
    char shaHex[65], mac[65], host[80];
    Sha256 c;
    if (q->file) memcpy(sha, q->sha, 32);
    else { sha256Init(&c); sha256Update(&c, q->text, q->len); sha256Final(&c, sha); }
    toHex(sha, 32, shaHex);
    uint32_t count = ++s->count;
    int n = snprintf(msg, sizeof(msg), "Q\n%s\n%s\n%lu\n%s\n%s\n%s", s->cn, s->sn, (unsigned long)count,
                     q->method, q->path, shaHex);
    if (n < 0 || n >= (int)sizeof(msg)) return SS_ERR_PROTO;
    macHex(s->cfg->key, 32, msg, mac);
    hostHeader(s->cfg, host, sizeof(host));
    n = snprintf(req, sizeof(req), "%s %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: " SS_AGENT "\r\nContent-Length: %lu\r\n"
                 "X-SS-Nonce: %s\r\nX-SS-Count: %lu\r\nX-SS-SHA256: %s\r\nX-SS-MAC: %s\r\n\r\n",
                 q->method, q->path, host, (unsigned long)q->len, s->sn, (unsigned long)count, shaHex, mac);
    if (n < 0 || n >= (int)sizeof(req)) return SS_ERR_PROTO;

    SsResult r = netIsOpen() ? SS_OK : netOpen(s->cfg->host, s->cfg->port, s->cfg->tls ? NET_TLS : NET_PLAIN);
    if (r == SS_OK) r = netSend(req, (uint32_t)n);
    if (r == SS_OK && !q->file) r = netSend(q->text, q->len);
    for (uint32_t off = 0; r == SS_OK && q->file && off < q->len;) {
        uint32_t k = q->len - off > sizeof(g_io) ? sizeof(g_io) : q->len - off;
        r = plRead(q->file, off, g_io, k) ? netSend(g_io, k) : SS_ERR_IO;
        off += k;
        g_ssMoved = off;
    }
    Head h;
    if (r == SS_OK) r = netFlush();
    if (r == SS_OK) r = httpHead(&h);
    if (r != SS_OK) return r;
    *answered = true;

    // Without a valid signature nothing is trusted, not even an error.
    snprintf(msg, sizeof(msg), "A\n%s\n%s\n%lu\n%d\n%s", s->cn, s->sn, (unsigned long)count, h.status, h.sha);
    macHex(s->cfg->key, 32, msg, mac);
    if (!sameHex(mac, h.mac)) return h.status == 200 ? SS_ERR_PROTO : unsignedStatus(h.status);

    uint32_t total = 0, got;
    const void *data;
    sha256Init(&c);
    for (;;) {
        r = httpBody(&data, &got);
        if (r != SS_OK) return r;
        if (got == 0) break;
        if (got > q->maxReply - total) return SS_ERR_PROTO;
        total += got;
        sha256Update(&c, data, got);
        if (h.status == 200 && q->sink && !q->sink(q->ctx, data, got)) return SS_ERR_IO;
    }
    sha256Final(&c, sha);
    toHex(sha, 32, shaHex);
    if (!sameHex(shaHex, h.sha)) return SS_ERR_PROTO;
    if (h.close) netClose();
    *status = h.status;
    return SS_OK;
}

SsResult ssRequest(SsSession *s, const SsReq *q, int *status)
{
    if (s->cfg->repo[0]) return ghRequest(s, q, status);
    bool reused = netIsOpen(), answered = false;
    *status = 0;
    SsResult r = attempt(s, q, status, &answered);
    if (r != SS_OK) netClose();
    // The other side may have closed a connection that had been idle for a while. Repeating is
    // not dangerous: version control stops the same thing from being uploaded twice.
    if (r == SS_ERR_NET && reused && !answered) {
        r = attempt(s, q, status, &answered);
        if (r != SS_OK) netClose();
    }
    return r;
}

// Unsigned request, only for the introduction. The response is one short line.
static SsResult plain(const SsConfig *c, const char *path, const char *body, char *out, uint32_t cap)
{
    char req[384], host[80];
    Head h;
    uint32_t total = 0, got;
    const void *data;
    hostHeader(c, host, sizeof(host));
    int n = snprintf(req, sizeof(req), "POST %s HTTP/1.1\r\nHost: %s\r\nUser-Agent: " SS_AGENT "\r\nContent-Length: %u\r\n\r\n%s",
                     path, host, (unsigned)strlen(body), body);
    if (n < 0 || n >= (int)sizeof(req)) return SS_ERR_PROTO;
    SsResult r = netOpen(c->host, c->port, c->tls ? NET_TLS : NET_PLAIN);
    if (r == SS_OK) r = netSend(req, (uint32_t)n);
    if (r == SS_OK) r = netFlush();
    if (r == SS_OK) r = httpHead(&h);
    if (r == SS_OK && h.status == 403) r = SS_ERR_AUTH;
    else if (r == SS_OK && h.status == 429) r = SS_ERR_SERVER;
    else if (r == SS_OK && h.status != 200) r = unsignedStatus(h.status);
    while (r == SS_OK) {
        r = httpBody(&data, &got);
        if (r != SS_OK || got == 0) break;
        if (got >= cap - total) { r = SS_ERR_PROTO; break; }
        memcpy(out + total, data, got);
        total += got;
    }
    if (r != SS_OK) { netClose(); return r; }
    out[total] = '\0';
    if (h.close) netClose();
    return SS_OK;
}

SsResult ssHello(SsSession *s, const SsConfig *cfg)
{
    uint8_t u[32];
    char body[64], out[64];
    const char *p = out;
    s->cfg = cfg;
    s->count = 0;
    if (cfg->repo[0]) return ghHello(cfg);
    plRandom(u);
    toHex(u, 16, s->cn);
    snprintf(body, sizeof(body), "%s %s", cfg->device, s->cn);
    SsResult r = plain(cfg, "/v1/hello", body, out, sizeof(out));
    if (r != SS_OK) return r;
    return token(&p, out + strlen(out), s->sn, sizeof(s->sn)) && isId(s->sn, 32) ? SS_OK : SS_ERR_PROTO;
}

SsResult ssPair(const char *address, const char *code, const char *name, SsConfig *out)
{
    char ck[13], cn[33], nameHex[64], msg[256], mac[65], reply[256], sn[33], proof[65];
    uint8_t unique[32];
    size_t n = 0;
    memset(out, 0, sizeof(*out));
    if (!ssParseAddress(address, out)) return SS_ERR_NET;
    for (; *code; code++) {
        char c = *code >= 'a' && *code <= 'z' ? *code - 32 : *code;
        if (c == '-' || c == ' ') continue;
        if (n == 12) return SS_ERR_AUTH;
        ck[n++] = c;
    }
    ck[n] = '\0';
    if (n != 12) return SS_ERR_AUTH;
    n = strlen(name);
    if (n == 0) { name = "3DS"; n = 3; }
    if (n > 30) for (n = 30; n && ((unsigned char)name[n] & 0xC0) == 0x80; n--); // without splitting a character
    toHex((const uint8_t *)name, n, nameHex);
    plRandom(unique);
    toHex(unique, 16, cn);

    snprintf(msg, sizeof(msg), "pair\n%s\n%s", cn, nameHex);
    macHex((uint8_t *)ck, 12, msg, mac);
    snprintf(msg, sizeof(msg), "%s %s %s", cn, nameHex, mac);
    SsResult r = plain(out, "/v1/pair", msg, reply, sizeof(reply));
    netClose();
    if (r != SS_OK) return r;
    const char *p = reply, *end = reply + strlen(reply);
    if (!token(&p, end, out->device, sizeof(out->device)) || !isId(out->device, 16) ||
        !token(&p, end, out->acct, sizeof(out->acct)) || !isId(out->acct, 16) ||
        !token(&p, end, sn, sizeof(sn)) || !isId(sn, 32) || !token(&p, end, proof, sizeof(proof))) return SS_ERR_PROTO;
    snprintf(msg, sizeof(msg), "paired\n%s\n%s\n%s\n%s", cn, sn, out->device, out->acct);
    macHex((uint8_t *)ck, 12, msg, mac);
    if (!sameHex(mac, proof)) return SS_ERR_PROTO; // it wasn't the server that generated the code
    snprintf(msg, sizeof(msg), "key\n%s\n%s\n%s", cn, sn, out->device);
    hmacSha256((uint8_t *)ck, 12, msg, strlen(msg), out->key);
    return SS_OK;
}
