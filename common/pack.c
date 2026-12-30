#include "pack.h"
#include <string.h>
#include "folder.h"
#include "sha256.h"

#define PATH_UNITS 512
#define MAX_DEPTH  8
#define MAX_PACK   (64u * 1024 * 1024)
#define HDR        32
#define ENT        8

uint8_t g_io[16384];
static uint16_t s_path[PATH_UNITS];
static PlDirEnt s_ent;

// ---- Buffered writing ----

typedef struct {
    PlFile f;
    bool on;
    uint32_t used, off;
    Sha256 all, entry;
    PackInfo *info;
    PlSave save;
    const SsFolder *fold;
} Writer;

static bool flush(Writer *w)
{
    if (w->used == 0) return true;
    if (w->on) {
        sha256Update(&w->all, g_io, w->used);
        if (!plWrite(w->f, w->off, g_io, w->used)) return false;
    }
    w->off += w->used;
    w->used = 0;
    return w->off <= MAX_PACK;
}

static bool put(Writer *w, const void *data, uint32_t len, bool inEntry)
{
    const uint8_t *p = data;
    if (inEntry) sha256Update(&w->entry, data, len);
    while (len) {
        uint32_t n = sizeof(g_io) - w->used;
        if (n > len) n = len;
        memcpy(g_io + w->used, p, n);
        w->used += n; p += n; len -= n;
        if (w->used == sizeof(g_io) && !flush(w)) return false;
    }
    return true;
}

static void entryHeader(uint8_t h[ENT], uint8_t type, uint32_t pathBytes, uint32_t size)
{
    h[0] = type; h[1] = 0;
    h[2] = (uint8_t)pathBytes; h[3] = (uint8_t)(pathBytes >> 8);
    for (int i = 0; i < 4; i++) h[4 + i] = (uint8_t)(size >> (8 * i));
}

static void mix(uint8_t digest[32], Sha256 *c)
{
    uint8_t h[32];
    sha256Final(c, h);
    for (int i = 0; i < 32; i++) digest[i] ^= h[i];
}

static bool putFile(Writer *w, uint32_t size)
{
    PlFile f;
    bool ok = plSaveFileOpen(w->save, s_path, false, 0, &f);
    if (!ok) return false;
    for (uint32_t off = 0; ok && off < size;) {
        uint32_t n = sizeof(g_io) - w->used;
        if (n > size - off) n = size - off;
        ok = plRead(f, off, g_io + w->used, n);
        if (!ok) break;
        sha256Update(&w->entry, g_io + w->used, n);
        w->used += n; off += n;
        if (w->used == sizeof(g_io)) ok = flush(w);
    }
    plClose(f);
    return ok;
}

// s_path[0..len) is the current folder, without a trailing slash ("" = root).
static bool walk(Writer *w, uint32_t len, int depth)
{
    PlDir d;
    int r;
    if (depth > MAX_DEPTH) return false;
    if (len == 0) { s_path[0] = '/'; s_path[1] = 0; }
    if (!plSaveDirOpen(w->save, s_path, &d)) return false;
    while ((r = plSaveDirNext(d, &s_ent)) == 1) {
        uint32_t n = 0;
        uint8_t h[ENT];
        while (n < PL_NAME_MAX && s_ent.name[n]) n++;
        if (n == 0 || n == PL_NAME_MAX || len + 1 + n + 1 > PATH_UNITS) { r = -1; break; }
        s_path[len] = '/';
        memcpy(s_path + len + 1, s_ent.name, (n + 1) * 2);
        uint32_t child = len + 1 + n;
        bool isDir = s_ent.isDir;
        uint32_t size = isDir ? 0 : s_ent.size;
        // In a folder of the SD card only the files of the save count. Its folders don't: the game makes them
        // even if there is nothing inside yet, and they would look like a change.
        if (w->fold && !(isDir ? ssFolderLeads(w->fold, s_path) : ssFolderHas(w->fold, s_path))) continue;
        if (w->fold && isDir) {
            if (walk(w, child, depth + 1)) continue;
            r = -1;
            break;
        }
        entryHeader(h, isDir ? 2 : 1, child * 2, size);
        sha256Init(&w->entry);
        if (!put(w, h, ENT, true) || !put(w, s_path, child * 2, true) ||
            (!isDir && !putFile(w, size))) { r = -1; break; }
        mix(w->info->digest, &w->entry);
        if (isDir) w->info->dirs++;
        if (!isDir) w->info->files++;
        else if (!walk(w, child, depth + 1)) { r = -1; break; }
    }
    plSaveDirClose(d);
    return r == 0;
}

PlStatus packCreate(uint64_t tid, const char *out, PackInfo *info)
{
    Writer w = {.info = info, .on = out != NULL, .fold = ssFolder(tid)};
    uint8_t head[HDR] = {'S', 'S', 'P', 'K', 1}, end[ENT] = {0};
    bool has = false, ok;
    uint64_t secure = 0;
    memset(info, 0, sizeof(*info));
    PlStatus st = plSaveOpen(tid, false, &w.save);
    if (st != PL_OK) return st;
    ok = w.fold || plSecureGet(tid, &has, &secure);
    if (!has) secure = 0;
    for (int i = 0; i < 8; i++) {
        head[8 + i] = (uint8_t)(tid >> (8 * i));
        head[24 + i] = (uint8_t)(secure >> (8 * i));
    }
    head[16] = has;
    PlFormat f = info->format = plSaveFormat(w.save);
    if (f.files && f.files < 0x8000 && f.dirs < 0x10000) {
        head[20] = (uint8_t)f.dirs; head[21] = (uint8_t)(f.dirs >> 8);
        head[22] = (uint8_t)f.files; head[23] = (uint8_t)(f.files >> 8 | (f.dup ? 0x80 : 0));
    }
    if (ok && w.on) { ok = plOpenWrite(out, &w.f); if (!ok) w.on = false; }
    sha256Init(&w.all);
    ok = ok && put(&w, head, HDR, false) && walk(&w, 0, 0) && put(&w, end, ENT, false) && flush(&w);
    plSaveClose(w.save);
    if (w.on) {
        ok = plClose(w.f) && ok;
        sha256Final(&w.all, info->sha);
        if (!ok) plDelete(out);
    }
    info->size = w.off;
    return ok ? PL_OK : PL_ERR;
}

// ---- Reading ----

typedef struct { uint8_t type; uint32_t pathBytes, size, data; } Entry;

static uint32_t le32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

// Reads the entry at `off`; leaves the path in s_path. Rejects odd paths ("..", empty ones).
static bool readEntry(PlFile f, uint32_t total, uint32_t off, Entry *e, Sha256 *c, const SsFolder *fold)
{
    uint8_t h[ENT];
    if (off > total || total - off < ENT || !plRead(f, off, h, ENT)) return false;
    e->type = h[0];
    e->pathBytes = h[2] | (uint32_t)h[3] << 8;
    e->size = le32(h + 4);
    e->data = off + ENT + e->pathBytes;
    if (e->type > 2 || h[1]) return false;
    if (e->type == 0) return e->pathBytes == 0 && e->size == 0 && off + ENT == total;
    uint32_t n = e->pathBytes / 2;
    if (e->pathBytes % 2 || n < 2 || n >= PATH_UNITS || (e->type == 2 && e->size)) return false;
    if (e->data > total || total - e->data < e->size) return false;
    if (!plRead(f, off + ENT, s_path, e->pathBytes)) return false;
    s_path[n] = 0;
    if (s_path[0] != '/') return false;
    for (uint32_t i = 0; i < n; i++) {
        if (s_path[i] == 0) return false;
        if (s_path[i] != '/') continue;
        uint16_t a = s_path[i + 1], b = a ? s_path[i + 2] : 0;
        if (a == 0 || a == '/') return false;
        if (a == '.' && (b == 0 || b == '/' || (b == '.' && (s_path[i + 3] == 0 || s_path[i + 3] == '/')))) return false;
    }
    if (c) { sha256Init(c); sha256Update(c, h, ENT); sha256Update(c, s_path, e->pathBytes); }
    return !fold || (e->type == 1 && ssFolderHas(fold, s_path)); // nothing outside the save gets written
}

static bool readHead(PlFile f, uint32_t total, uint64_t tid, bool *has, uint64_t *secure, PlFormat *fmt)
{
    uint8_t h[HDR];
    if (total < HDR + ENT || total > MAX_PACK || !plRead(f, 0, h, HDR)) return false;
    if (memcmp(h, "SSPK", 4) != 0 || le32(h + 4) != 1) return false;
    if ((le32(h + 8) | (uint64_t)le32(h + 12) << 32) != tid) return false;
    *has = le32(h + 16) != 0;
    *fmt = (PlFormat){h[20] | (uint32_t)h[21] << 8, h[22] | (h[23] & 0x7Fu) << 8, h[23] >> 7};
    *secure = le32(h + 24) | (uint64_t)le32(h + 28) << 32;
    return true;
}

bool packCheck(uint64_t tid, const char *path, PackInfo *info)
{
    PlFile f;
    Entry e = {0};
    Sha256 c;
    bool has, ok;
    uint64_t sec;
    memset(info, 0, sizeof(*info));
    if (!plOpenRead(path, &f, &info->size)) return false;
    ok = readHead(f, info->size, tid, &has, &sec, &info->format);
    for (uint32_t off = HDR; ok; off = e.data + e.size) {
        ok = readEntry(f, info->size, off, &e, &c, ssFolder(tid));
        if (!ok || e.type == 0) break;
        for (uint32_t done = 0; ok && done < e.size;) {
            uint32_t n = e.size - done > sizeof(g_io) ? sizeof(g_io) : e.size - done;
            ok = plRead(f, e.data + done, g_io, n);
            if (ok) sha256Update(&c, g_io, n);
            done += n;
        }
        mix(info->digest, &c);
        info->files += e.type == 1;
        info->dirs += e.type == 2;
    }
    plClose(f);
    return ok;
}

static bool emptySave(PlSave s)
{
    // One entry at a time: deleting while walking the folder is not safe.
    for (int guard = 0; guard < 20000; guard++) {
        static const uint16_t root[2] = {'/', 0};
        PlDir d;
        if (!plSaveDirOpen(s, root, &d)) return false;
        int r = plSaveDirNext(d, &s_ent);
        plSaveDirClose(d);
        if (r <= 0) return r == 0;
        s_path[0] = '/';
        memcpy(s_path + 1, s_ent.name, sizeof(s_ent.name));
        if (!plSaveRemove(s, s_path, s_ent.isDir)) return false;
    }
    return false;
}

// Leaves in s_path the first file of the save it finds. 1 there is one, 0 none, -1 error.
static int findFile(PlSave s, const SsFolder *fold, uint32_t len, int depth)
{
    PlDir d;
    int r;
    if (depth > MAX_DEPTH) return -1;
    if (len == 0) { s_path[0] = '/'; s_path[1] = 0; }
    if (!plSaveDirOpen(s, s_path, &d)) return -1;
    while ((r = plSaveDirNext(d, &s_ent)) == 1) {
        uint32_t n = 0;
        while (n < PL_NAME_MAX && s_ent.name[n]) n++;
        if (n == 0 || n == PL_NAME_MAX || len + 1 + n + 1 > PATH_UNITS) { r = -1; break; }
        s_path[len] = '/';
        memcpy(s_path + len + 1, s_ent.name, (n + 1) * 2);
        if (!s_ent.isDir) { if (ssFolderHas(fold, s_path)) break; }
        else if (ssFolderLeads(fold, s_path) && (r = findFile(s, fold, len + 1 + n, depth + 1)) != 0) break;
    }
    plSaveDirClose(d);
    return r;
}

static bool emptyFolder(PlSave s, const SsFolder *fold)
{
    for (int guard = 0; guard < 20000; guard++) {
        int r = findFile(s, fold, 0, 0);
        if (r <= 0) return r == 0;
        if (!plSaveRemove(s, s_path, false)) return false;
    }
    return false;
}

// The folders on the way to s_path. If one can't be made, creating the file will tell.
static void makeWay(PlSave s)
{
    for (uint32_t i = 1; s_path[i]; i++) {
        if (s_path[i] != '/') continue;
        s_path[i] = 0;
        plSaveMkdir(s, s_path);
        s_path[i] = '/';
    }
}

static bool copyFile(PlSave s, PlFile pack, const Entry *e)
{
    PlFile f;
    if (!plSaveFileOpen(s, s_path, true, e->size, &f)) return false;
    bool ok = true;
    for (uint32_t done = 0; ok && done < e->size;) {
        uint32_t n = e->size - done > sizeof(g_io) ? sizeof(g_io) : e->size - done;
        ok = plRead(pack, e->data + done, g_io, n) && plWrite(f, done, g_io, n);
        done += n;
    }
    return plClose(f) && ok;
}

PlStatus packApply(uint64_t tid, const char *path, bool *touched)
{
    PlFile f;
    PlSave s;
    Entry e = {0};
    uint32_t total;
    bool has, had = false, ok;
    uint64_t secure, old = 0;
    PlFormat fmt;
    const SsFolder *fold = ssFolder(tid);
    *touched = false;
    if (!plOpenRead(path, &f, &total)) return PL_ERR;
    if (!readHead(f, total, tid, &has, &secure, &fmt)) { plClose(f); return PL_ERR; }
    PlStatus st = plSaveOpen(tid, true, &s);
    if (st != PL_OK) { plClose(f); return st; }

    *touched = true;
    ok = fold ? emptyFolder(s, fold) : emptySave(s);
    // walk() writes each folder before its contents, so one pass is enough.
    for (uint32_t off = HDR; ok; off = e.data + e.size) {
        ok = readEntry(f, total, off, &e, NULL, fold);
        if (!ok || e.type == 0) break;
        if (fold) makeWay(s);
        ok = e.type == 2 ? plSaveMkdir(s, s_path) : copyFile(s, f, &e);
    }
    plClose(f);
    ok = ok && plSaveCommit(s);
    // The secure value goes with its save; otherwise the game would treat it as tampered with.
    if (ok && !fold) ok = plSecureGet(tid, &had, &old);
    if (ok && !fold && (had != has || (has && old != secure))) ok = plSecureSet(tid, has, secure);
    plSaveClose(s);
    return ok ? PL_OK : PL_ERR;
}
