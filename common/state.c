// Each game's state on the SD card: written by the sysmodule and read by the app.
#include "engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "sha256.h"

void ssGamePath(char *out, size_t cap, const char *dir, uint64_t tid, const char *ext)
{
    char t[17];
    ssFormatTid(tid, t);
    snprintf(out, cap, "%s/%s%s", dir, t, ext);
}

bool ssWord(const char **p, const char *end, char *out, size_t cap)
{
    size_t n = 0;
    while (*p < end && (**p == ' ' || **p == '\n')) (*p)++;
    while (*p < end && **p != ' ' && **p != '\n') {
        if (n + 1 >= cap) return false;
        out[n++] = *(*p)++;
    }
    out[n] = '\0';
    return n > 0;
}

bool ssNumber(const char **p, const char *end, uint32_t *v)
{
    char w[12];
    if (!ssWord(p, end, w, sizeof(w)) || strspn(w, "0123456789") != strlen(w)) return false;
    *v = (uint32_t)strtoul(w, NULL, 10);
    return true;
}

bool ssDeviceName(const char **p, const char *end, char out[24])
{
    char w[80];
    out[0] = '\0';
    if (!ssWord(p, end, w, sizeof(w))) return false;
    if (strcmp(w, "-") == 0) return true;
    size_t n = strlen(w) / 2;
    if (strlen(w) % 2) return false;
    if (n > 23) n = 23;
    if (!fromHex(w, (uint8_t *)out, n)) return false;
    out[n] = '\0';
    return true;
}

bool ssStateParse(SsGameState *g, const char *acct, const char *text, size_t len)
{
    char w[65];
    const char *p = text, *end = text + len;
    memset(g, 0, sizeof(*g));
    g->status = ST_NONE;
    if (!ssWord(&p, end, w, sizeof(w)) || strcmp(w, "SS1") != 0 || !ssWord(&p, end, w, sizeof(w))) return false;
    bool same = acct == NULL || strcmp(w, acct) == 0;
    SsGameState t = *g;
    if (!ssNumber(&p, end, &t.base) || !ssWord(&p, end, w, sizeof(w)) || strlen(w) != 64 || !fromHex(w, t.digest, 32) ||
        !ssWord(&p, end, w, sizeof(w)) || strlen(w) != 1) return false;
    t.status = (SsStatus)w[0];
    if (!ssNumber(&p, end, &t.remote) || !ssNumber(&p, end, &t.backups) || !ssDeviceName(&p, end, t.device)) return false;
    if (same) *g = t;
    else g->backups = t.backups; // another account: its versions don't count, its backups are still there
    return true;
}

size_t ssStateFormat(const SsGameState *g, const char *acct, char *out, size_t cap)
{
    char d[65], dev[48] = "-";
    toHex(g->digest, 32, d);
    if (g->device[0]) toHex((const uint8_t *)g->device, strlen(g->device), dev);
    int n = snprintf(out, cap, "SS1 %s %lu %s %c %lu %lu %s\n", acct, (unsigned long)g->base, d, (char)g->status,
                     (unsigned long)g->remote, (unsigned long)g->backups, dev);
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}
