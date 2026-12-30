#include "icondb.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "github.h"
#include "http.h"
#include "savesync.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_THREAD_LOCALS
#define STBI_NO_SIMD
#define STBI_MAX_DIMENSIONS 256
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "stb_image.h"
#pragma GCC diagnostic pop

#define HOST "raw.githubusercontent.com"
#define MAX_JPG 32768

static const char *const KINDS[] = {"base", "digital-demos", "kiosk-demos", "region-free", "unknown-other", "videos", "virtual-console"};
static char s_commit[41];
static uint32_t *s_list, s_count; // unique ID << 8 | position in KINDS, in order

bool dbLoad(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f) - 40;
    rewind(f);
    s_list = n > 0 && n % 4 == 0 ? malloc((size_t)n) : NULL;
    bool ok = s_list && fread(s_commit, 1, 40, f) == 40 && fread(s_list, 1, (size_t)n, f) == (size_t)n;
    s_count = ok ? (uint32_t)n / 4 : 0;
    fclose(f);
    return ok;
}

static const char *kind(uint64_t tid)
{
    uint32_t id = (uint32_t)tid >> 8, a = 0, b = s_count;
    if (tid >> 32 != 0x00040000 || (tid & 0xFF)) return NULL;
    while (a < b) {
        uint32_t m = (a + b) / 2, v = s_list[m] >> 8;
        if (v == id) return (s_list[m] & 0xFF) < sizeof(KINDS) / sizeof(*KINDS) ? KINDS[s_list[m] & 0xFF] : NULL;
        if (v < id) a = m + 1; else b = m;
    }
    return NULL;
}

bool dbHas(uint64_t tid) { return kind(tid) != NULL; }
void dbClose(void) { netClose(); }

bool dbDecode(const void *jpg, uint32_t len, uint16_t out[48 * 48])
{
    int w, h, n;
    if (!stbi_info_from_memory(jpg, (int)len, &w, &h, &n) || w != 48 || h != 48) return false;
    uint8_t *px = stbi_load_from_memory(jpg, (int)len, &w, &h, &n, 3);
    if (!px) return false;
    for (int i = 0; i < 48 * 48; i++) { // inside each block, x and y take turns in the bits of the position
        int b = i / 64, x = b % 6 * 8 + ((i & 1) | (i >> 1 & 2) | (i >> 2 & 4)), y = b / 6 * 8 + ((i >> 1 & 1) | (i >> 2 & 2) | (i >> 3 & 4));
        const uint8_t *p = px + (y * 48 + x) * 3;
        out[i] = (uint16_t)(p[0] >> 3 << 11 | p[1] >> 2 << 5 | p[2] >> 3);
    }
    stbi_image_free(px);
    return true;
}

static SsResult get(uint64_t tid, const char *where, uint8_t *to, uint32_t *len, int *status, bool *answered)
{
    static char req[400];
    char t[17];
    Head h;
    const void *data;
    uint32_t got;
    ssFormatTid(tid, t);
    int n = snprintf(req, sizeof(req), "GET /ghost-land/3dsdb/%s/db/3ds/%s/%s/icon.jpg HTTP/1.1\r\nHost: " HOST "\r\nUser-Agent: " SS_AGENT "\r\nAccept: */*\r\n\r\n",
                     s_commit, where, t);
    bool fake = g_ghKind == NET_PLAIN; // the tests' GitHub, which is also every other site
    SsResult r = netIsOpen() ? SS_OK : netOpen(fake ? g_ghWeb : HOST, fake ? g_ghPort : 443, g_ghKind);
    if (r == SS_OK) r = netSend(req, (uint32_t)n);
    if (r == SS_OK) r = netFlush();
    if (r == SS_OK) r = httpHead(&h);
    if (r != SS_OK) return r;
    *answered = true;
    *len = 0;
    while ((r = httpBody(&data, &got)) == SS_OK && got) {
        if (got > MAX_JPG - *len) return SS_ERR_PROTO;
        memcpy(to + *len, data, got);
        *len += got;
    }
    if (h.close) netClose();
    *status = h.status;
    return r;
}

SsResult dbIcon(uint64_t tid, uint16_t out[48 * 48], int *status)
{
    static uint8_t jpg[MAX_JPG];
    uint32_t len = 0;
    const char *where = kind(tid);
    bool reused = netIsOpen(), answered = false;
    *status = 404;
    if (!where) return SS_OK;
    SsResult r = get(tid, where, jpg, &len, status, &answered);
    if (r == SS_ERR_NET && reused && !answered) { // it had already been closed
        netClose();
        r = get(tid, where, jpg, &len, status, &answered);
    }
    if (r != SS_OK) { netClose(); return r; }
    if (*status == 200 && !dbDecode(jpg, len, out)) *status = 415;
    return SS_OK;
}
