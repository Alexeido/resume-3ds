#include "http.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include "net.h"
#include "pack.h"

// What has been received and not read yet is s_in[s_at..s_end).
static char s_in[2048];
static uint32_t s_at, s_end;
char *g_httpTo;
static struct { bool chunked, crlf, done, toEnd; uint32_t left; } s_body;

static SsResult fill(void)
{
    s_at = s_end = 0;
    SsResult r = netRecv(s_in, sizeof(s_in), &s_end);
    return r == SS_OK && s_end == 0 ? SS_ERR_NET : r;
}

// One line without its line ending. Lines that are too long get cut: none of ours are.
static SsResult readLine(char *out, uint32_t cap)
{
    uint32_t n = 0;
    for (uint32_t total = 0; total < 16384; total++) {
        if (s_at == s_end) { SsResult r = fill(); if (r != SS_OK) return r; }
        char c = s_in[s_at++];
        if (c == '\n') { if (n && out[n - 1] == '\r') n--; out[n] = '\0'; return SS_OK; }
        if (n + 1 < cap) out[n++] = c;
    }
    return SS_ERR_PROTO;
}

static bool headerValue(const char *line, const char *name, char *out, size_t cap)
{
    size_t n = strlen(name);
    if (strncasecmp(line, name, n) != 0 || line[n] != ':') return false;
    line += n + 1;
    while (*line == ' ') line++;
    if (strlen(line) >= cap) return false;
    strcpy(out, line);
    return true;
}

uint32_t httpDate(const char *s) // "Tue, 29 Dec 2026 12:19:11 GMT"
{
    static const char mon[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    char m[4];
    if (strlen(s) < 25) return 0;
    snprintf(m, sizeof(m), "%.3s", s + 8);
    const char *k = strstr(mon, m);
    int d = atoi(s + 5), y = atoi(s + 12), mo = k ? (int)(k - mon) / 3 + 1 : 0;
    if (!mo || y < 2020) return 0;
    if (mo <= 2) { y--; mo += 12; } // days since 1970, with the year starting in March
    long days = 365L * y + y / 4 - y / 100 + y / 400 + (153 * (mo - 3) + 2) / 5 + d - 719469;
    return (uint32_t)days * 86400u + (uint32_t)(atoi(s + 17) * 3600 + atoi(s + 20) * 60 + atoi(s + 23));
}

SsResult httpHead(Head *h)
{
    static char line[1800]; // where GitHub sends its downloads takes up more than 1000
    char v[24];
    bool haveLen = false;
    memset(h, 0, sizeof(*h));
    memset(&s_body, 0, sizeof(s_body));
    s_at = s_end = 0;
    SsResult r = readLine(line, sizeof(line));
    if (r != SS_OK) return r;
    if (strncmp(line, "HTTP/1.", 7) != 0) return SS_ERR_PROTO;
    h->status = atoi(line + 9);
    h->close = line[7] == '0';
    for (int i = 0; i < 100; i++) {
        r = readLine(line, sizeof(line));
        if (r != SS_OK) return r;
        if (line[0] == '\0') {
            // GitHub rejects an expired token without saying how long the response is: it ends when the
            // connection closes. Only accepted for errors; partial data would look complete.
            s_body.toEnd = !haveLen && !h->chunked;
            if (s_body.toEnd) {
                if (h->status < 400) return SS_ERR_PROTO;
                h->close = true;
                s_body.left = 65536;
                return SS_OK;
            }
            s_body.chunked = h->chunked;
            s_body.done = !h->chunked && s_body.left == 0;
            if (h->chunked) s_body.left = 0;
            return SS_OK;
        }
        if (headerValue(line, "Content-Length", v, sizeof(v)) && v[0] >= '0' && v[0] <= '9') {
            s_body.left = (uint32_t)strtoul(v, NULL, 10);
            haveLen = true;
        } else if (headerValue(line, "Transfer-Encoding", v, sizeof(v))) h->chunked = strcasecmp(v, "chunked") == 0;
        else if (headerValue(line, "Connection", v, sizeof(v))) h->close |= strcasecmp(v, "close") == 0;
        else if (g_httpTo && headerValue(line, "Location", g_httpTo, HTTP_TO_MAX)) continue;
        else if (headerValue(line, "Date", h->date, sizeof(h->date))) continue;
        else if (!headerValue(line, "X-SS-SHA256", h->sha, sizeof(h->sha))) headerValue(line, "X-SS-MAC", h->mac, sizeof(h->mac));
    }
    return SS_ERR_PROTO;
}

SsResult httpBody(const void **data, uint32_t *got)
{
    char line[64];
    SsResult r;
    *got = 0;
    if (s_body.done) return SS_OK;
    if (s_body.crlf) { // the line break that closes the previous chunk
        r = readLine(line, sizeof(line));
        if (r != SS_OK) return r;
        s_body.crlf = false;
    }
    if (s_body.chunked && s_body.left == 0) {
        char *end;
        r = readLine(line, sizeof(line));
        if (r != SS_OK) return r;
        s_body.left = (uint32_t)strtoul(line, &end, 16);
        if (end == line) return SS_ERR_PROTO;
        if (s_body.left == 0) {
            do { r = readLine(line, sizeof(line)); } while (r == SS_OK && line[0]);
            s_body.done = r == SS_OK;
            return r;
        }
    }
    if (s_at < s_end) {
        *got = s_end - s_at < s_body.left ? s_end - s_at : s_body.left;
        *data = s_in + s_at;
        s_at += *got;
    } else {
        r = netRecv(g_io, s_body.left < sizeof(g_io) ? s_body.left : sizeof(g_io), got);
        if (s_body.toEnd && (r == SS_ERR_NET || (r == SS_OK && *got == 0))) { *got = 0; s_body.done = true; return SS_OK; }
        if (r != SS_OK) return r;
        if (*got == 0) return SS_ERR_NET;
        *data = g_io;
    }
    s_body.left -= *got;
    if (s_body.left == 0) { s_body.crlf = s_body.chunked; s_body.done = !s_body.chunked; }
    return SS_OK;
}
