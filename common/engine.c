#include "engine.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pack.h"
#include "sha256.h"

#define KEEP_BACKUPS 5
#define MAX_PACK (64u * 1024 * 1024)

typedef struct {
    uint64_t tid;
    uint32_t version, size;
    uint8_t digest[32];
    char device[24];
} Remote;

static SsConfig s_cfg;
static SsSession s_ses;
static SsGameList s_local, s_synced;
static Remote s_remote[SS_MAX_GAMES];
static uint32_t s_remoteCount;
static char s_text[SS_GAMES_MAX_BYTES];

// ---- Small files ----

typedef enum { RD_OK, RD_MISSING, RD_ERROR } ReadRes;

static ReadRes readText(const char *path, char *buf, uint32_t cap, uint32_t *len)
{
    PlFile f;
    *len = 0;
    if (!plExists(path)) return RD_MISSING;
    if (!plOpenRead(path, &f, len)) return RD_ERROR;
    bool ok = *len <= cap && plRead(f, 0, buf, *len);
    plClose(f);
    return ok ? RD_OK : RD_ERROR;
}

static bool writeText(const char *path, const char *data, uint32_t len)
{
    char tmp[96];
    PlFile f;
    snprintf(tmp, sizeof(tmp), "%s.new", path);
    if (!plOpenWrite(tmp, &f)) return false;
    bool ok = plWrite(f, 0, data, len);
    ok = plClose(f) && ok;
    return ok && plRename(tmp, path);
}

static bool loadState(uint64_t tid, SsGameState *g)
{
    char path[64], buf[256];
    uint32_t len;
    ssGamePath(path, sizeof(path), SS_STATE_DIR, tid, ".txt");
    ReadRes r = readText(path, buf, sizeof(buf), &len);
    if (r == RD_ERROR) return false;
    // Missing or unreadable: as if it had never been synced. The worst that can happen is
    // that the user gets asked; a save is never chosen on its own.
    ssStateParse(g, s_cfg.acct, buf, r == RD_OK ? len : 0);
    return true;
}

static bool saveState(uint64_t tid, const SsGameState *g)
{
    char path[64], buf[256];
    size_t n = ssStateFormat(g, s_cfg.acct, buf, sizeof(buf));
    ssGamePath(path, sizeof(path), SS_STATE_DIR, tid, ".txt");
    return n && writeText(path, buf, (uint32_t)n);
}

// ---- Writing a save to the console ----
//
// ---- The light ----
//
// On for as long as the console should not be turned off: something is being uploaded, downloaded or written. It is put
// out at the end of the pass and not of each game, so that it doesn't flicker between one and the next.
static bool s_lit, s_moved;
static void lightOn(void)
{
    if (!s_lit) plLight(PL_LIGHT_BUSY);
    s_lit = true;
}
static void moved(void) { s_moved = true; plMoved(); }
static SsResult lightOut(SsResult r)
{
    if (s_lit) plLight(r == SS_OK && s_moved ? PL_LIGHT_DONE : PL_LIGHT_OFF);
    s_lit = s_moved = false;
    return r;
}

// restore.txt = "<TID> <package>\n". It exists from before the save is touched until it
// has been verified. If the console loses power halfway, ssRecover() does it again.

static bool journalWrite(uint64_t tid, const char *pack)
{
    char buf[128], t[17];
    ssFormatTid(tid, t);
    int n = snprintf(buf, sizeof(buf), "%s %s\n", t, pack);
    return n < (int)sizeof(buf) && writeText(SS_JOURNAL_FILE, buf, (uint32_t)n);
}

// Applies and reads back, to check that it ended up exactly as intended.
static PlStatus applyChecked(uint64_t tid, const char *pack, const uint8_t want[32], bool *touched)
{
    PackInfo now;
    PlStatus st = packApply(tid, pack, touched);
    if (st != PL_OK) return st;
    st = packCreate(tid, NULL, &now);
    return st == PL_OK && memcmp(now.digest, want, 32) == 0 ? PL_OK : PL_ERR;
}

SsResult ssRecover(void)
{
    char buf[128], t[20], pack[96], cur[80];
    uint32_t len;
    uint64_t tid;
    PackInfo info, now;
    bool touched;
    ReadRes r = readText(SS_JOURNAL_FILE, buf, sizeof(buf), &len);
    if (r == RD_MISSING) return SS_OK;
    if (r == RD_ERROR) return SS_ERR_IO;
    const char *p = buf;
    if (!ssWord(&p, buf + len, t, sizeof(t)) || !ssParseTid(t, strlen(t), &tid) || !ssWord(&p, buf + len, pack, sizeof(pack)) ||
        !packCheck(tid, pack, &info)) {
        plLog("restore.txt no sirve; se descarta");
        plDelete(SS_JOURNAL_FILE);
        return SS_ERR_SAVE;
    }
    PlStatus st = plHold(tid);
    if (st != PL_OK) return SS_CANCELLED;
    lightOn();
    // In case it was played in between with the module off: keep whatever is there.
    ssGamePath(cur, sizeof(cur), SS_BACKUP_DIR, tid, "-apagon.sspk");
    packCreate(tid, cur, &now);
    st = applyChecked(tid, pack, info.digest, &touched);
    plRelease();
    plLog("%s: partida a medias por un apagon: %s", t, st == PL_OK ? "terminada" : "se reintentara");
    if (st == PL_NOSAVE) { plDelete(SS_JOURNAL_FILE); return SS_ERR_SAVE; }
    if (st != PL_OK) return st == PL_BUSY ? SS_CANCELLED : SS_ERR_SAVE;
    plDelete(SS_JOURNAL_FILE);
    return SS_OK;
}

static void backupPath(char *out, size_t cap, uint64_t tid, uint32_t n)
{
    char ext[24];
    snprintf(ext, sizeof(ext), "-%05lu.sspk", (unsigned long)n);
    ssGamePath(out, cap, SS_BACKUP_DIR, tid, ext);
}

static PlStatus restoreHeld(uint64_t tid, SsGameState *g, const char *pack, const uint8_t want[32])
{
    char bak[80], old[80];
    PackInfo info, check;
    bool touched = false;
    backupPath(bak, sizeof(bak), tid, g->backups + 1);
    PlStatus st = packCreate(tid, bak, &info);
    if (st != PL_OK) return st;
    if (!packCheck(tid, bak, &check) || memcmp(check.digest, info.digest, 32) != 0) return PL_ERR;
    g->backups++;
    if (!saveState(tid, g)) return PL_ERR;
    if (g->backups > KEEP_BACKUPS) {
        backupPath(old, sizeof(old), tid, g->backups - KEEP_BACKUPS);
        plDelete(old);
    }
    if (!journalWrite(tid, pack)) return PL_ERR;

    st = applyChecked(tid, pack, want, &touched);
    if (st != PL_OK && touched) {
        bool t2;
        plLog("la partida nueva no entro bien; se vuelve a la anterior");
        if (!journalWrite(tid, bak)) return PL_ERR;
        if (applyChecked(tid, bak, info.digest, &t2) != PL_OK) return PL_ERR; // noted down for a retry
    }
    plDelete(SS_JOURNAL_FILE);
    return st;
}

// Copies the current save, writes the new one and, if anything fails, goes back to the old one.
// `create`: there is no save here yet; it is created first with those dimensions.
static PlStatus restore(uint64_t tid, SsGameState *g, const char *pack, const uint8_t want[32], const PlFormat *create)
{
    PlStatus st = plHold(tid);
    if (st != PL_OK) return st;
    lightOn();
    if (create) st = plSaveCreate(tid, *create);
    // If power is lost right here an empty save remains: next time it is downloaded all the same.
    if (st == PL_OK) st = restoreHeld(tid, g, pack, want);
    plRelease();
    return st;
}

// ---- Server ----

typedef struct { PlFile f; uint32_t off; } FileSink;

static bool toFile(void *ctx, const void *data, uint32_t len)
{
    FileSink *s = ctx;
    if (!plWrite(s->f, s->off, data, len)) return false;
    s->off += len;
    g_ssMoved = s->off;
    return true;
}

typedef struct { char line[256]; uint32_t used; bool end, bad; } LineSink;

static void remoteLine(LineSink *s)
{
    char w[65];
    const char *p = s->line, *end = s->line + s->used;
    if (s->used == 3 && memcmp(s->line, "end", 3) == 0) { s->end = true; return; }
    if (s->end || s_remoteCount >= SS_MAX_GAMES) { s->bad = true; return; }
    Remote *r = &s_remote[s_remoteCount];
    if (ssWord(&p, end, w, sizeof(w)) && ssParseTid(w, strlen(w), &r->tid) && ssIsGameTitle(r->tid) &&
        ssNumber(&p, end, &r->version) && ssWord(&p, end, w, sizeof(w)) && strlen(w) == 64 && fromHex(w, r->digest, 32) &&
        ssNumber(&p, end, &r->size) && ssDeviceName(&p, end, r->device)) s_remoteCount++;
    else s->bad = true;
}

static bool toLines(void *ctx, const void *data, uint32_t len)
{
    LineSink *s = ctx;
    for (const char *c = data; len--; c++) {
        if (*c == '\n') { remoteLine(s); s->used = 0; }
        else if (s->used < sizeof(s->line)) s->line[s->used++] = *c;
        else return false;
    }
    return !s->bad;
}

static size_t addOp(size_t n, char op, uint64_t tid)
{
    char t[17], name[82] = "", hex[165] = "";
    ssFormatTid(tid, t);
    if (op == '+' && plTitleName(tid, name, sizeof(name))) toHex((uint8_t *)name, strlen(name), hex);
    int k = snprintf(s_text + n, sizeof(s_text) - n, "%c%s%s%s\n", op, t, hex[0] ? " " : "", hex);
    return k > 0 && (size_t)k < sizeof(s_text) - n ? n + (size_t)k : 0;
}

static bool readList(const char *path, SsGameList *l, bool *missing)
{
    uint32_t len;
    ReadRes r = readText(path, s_text, sizeof(s_text), &len);
    *missing = r == RD_MISSING;
    ssListParse(l, s_text, r == RD_OK ? len : 0);
    return r != RD_ERROR;
}

static bool writeList(const char *path, const char *header)
{
    size_t h = strlen(header), n = 0;
    memcpy(s_text, header, h);
    for (uint32_t i = 0; i < s_local.count && h + n + SS_LINE_LEN <= sizeof(s_text); i++, n += SS_LINE_LEN) {
        ssFormatTid(s_local.ids[i], s_text + h + n);
        s_text[h + n + 16] = '\n';
    }
    return writeText(path, s_text, (uint32_t)(h + n));
}

// Merges this console's list with the account's and gets the latest version of each game.
static SsResult syncList(void)
{
    char header[24];
    bool noLocal, noSynced, more = true;
    uint32_t len;
    LineSink sink;
    snprintf(header, sizeof(header), "#%s\n", s_cfg.acct);

    if (!readList(SS_SYNCED_FILE, &s_synced, &noSynced)) return SS_ERR_IO;
    // The stored list is from another account: it can't tell what has been removed.
    if (noSynced || readText(SS_SYNCED_FILE, s_text, sizeof(s_text), &len) != RD_OK ||
        len < 18 || memcmp(s_text, header, 18) != 0) { s_synced.count = 0; noSynced = true; }
    if (!readList(SS_GAMES_FILE, &s_local, &noLocal)) return SS_ERR_IO;

    // Names take up space, so more than one batch may be needed.
    uint32_t add = 0, del = 0;
    while (more) {
        size_t n = 0;
        more = false;
        for (; add < s_local.count; add++) {
            if (ssListContains(&s_synced, s_local.ids[add])) continue;
            size_t k = addOp(n, '+', s_local.ids[add]);
            if (!k) { more = true; break; }
            n = k;
        }
        // If games.txt doesn't exist it has been lost, it doesn't mean everything was deselected.
        for (; !more && !noLocal && del < s_synced.count; del++) {
            if (ssListContains(&s_local, s_synced.ids[del])) continue;
            size_t k = addOp(n, '-', s_synced.ids[del]);
            if (!k) { more = true; break; }
            n = k;
        }
        s_remoteCount = 0;
        memset(&sink, 0, sizeof(sink));
        SsReq q = {.method = "POST", .path = "/v1/sync", .text = s_text, .len = (uint32_t)n,
                   .maxReply = 128 * 1024, .sink = toLines, .ctx = &sink};
        int status;
        SsResult r = ssRequest(&s_ses, &q, &status);
        if (r == SS_ERR_IO) r = SS_ERR_PROTO;
        if (r != SS_OK) return r;
        if (status != 200) return SS_ERR_SERVER;
        if (!sink.end || sink.bad) return SS_ERR_PROTO;
    }

    // By id, whatever the cloud's order is: that is how the app can tell which ones are behind (watchPass).
    for (uint32_t i = 1; i < s_remoteCount; i++) {
        static Remote one;
        uint32_t k = i;
        one = s_remote[i];
        for (; k && s_remote[k - 1].tid > one.tid; k--) s_remote[k] = s_remote[k - 1];
        if (k != i) s_remote[k] = one;
    }

    // If the user changed the list in the meantime, don't overwrite it: it will be done later.
    uint32_t before = s_local.count;
    bool same = before == s_remoteCount;
    s_synced = s_local;
    if (!readList(SS_GAMES_FILE, &s_local, &noLocal)) return SS_ERR_IO;
    if (s_local.count != before) return SS_CANCELLED;
    for (uint32_t i = 0; i < before; i++) if (!ssListContains(&s_synced, s_local.ids[i])) return SS_CANCELLED;
    s_local.count = 0;
    for (uint32_t i = 0; i < s_remoteCount; i++) {
        if (!ssListContains(&s_synced, s_remote[i].tid)) same = false;
        ssListAdd(&s_local, s_remote[i].tid);
    }
    if ((!same || noLocal) && !writeList(SS_GAMES_FILE, "")) return SS_ERR_IO;
    return writeList(SS_SYNCED_FILE, header) ? SS_OK : SS_ERR_IO;
}

// `saved`: when the game wrote it. Deletes the package.
// ---- How long an upload takes, and how it is going ----

volatile SsProgress g_ssNow;

static void doing(SsDoing what, uint32_t size)
{
    g_ssMoved = 0;
    g_ssNow.size = size;
    g_ssNow.doing = what;
}

static void finished(uint64_t tid, SsStatus status)
{
    uint32_t n = g_ssNow.fin % 8;
    g_ssNow.last[n].tid = (uint32_t)tid;
    g_ssNow.last[n].status = status;
    g_ssNow.fin++;
}

#define RATE_MIN (64 * 1024) // in a smaller one, what takes time is not its size
#define RATE_AGE 3600         // seconds; it may be another Wi-Fi by now
static uint32_t s_rate, s_rateAt, s_down, s_downAt;
static volatile uint32_t s_sendEnds;
static bool s_later; // some upload has been left for another moment

static uint32_t recent(uint32_t rate, uint32_t at) { return plNow() - at < RATE_AGE ? rate : 0; }
uint32_t ssRate(void) { return recent(s_rate, s_rateAt); }
static uint32_t sendSecs(uint32_t size) { uint32_t rate = ssRate(); return rate ? size / rate + 3 : 0; }
uint32_t ssSendLeft(void)
{
    uint32_t ends = s_sendEnds, now = plNow();
    return ends > now ? ends - now : 0;
}

static bool goodMoment(uint64_t tid, uint32_t size, bool up)
{
    uint32_t down = recent(s_down, s_downAt), secs = up ? sendSecs(size) : down ? size / down + 1 : 0;
    if (plTimeFor(secs, up)) return true;
    plLog("%08lX: se %s más tarde (%lu KB, unos %lu s)", (unsigned long)(uint32_t)tid, up ? "subirá" : "bajará", (unsigned long)(size / 1024), (unsigned long)secs);
    s_later = true;
    return false;
}

static void sent(uint32_t size, uint32_t secs, SsResult r)
{
    s_sendEnds = 0;
    if (size < RATE_MIN || secs > 3600) return; // or the clock has been changed meanwhile
    uint32_t rate = size / (secs > 2 ? secs - 2 : 1); // two seconds go in asking and answering
    if (r != SS_OK && (r != SS_CANCELLED || secs < 8 || (ssRate() && rate >= ssRate()))) return; // cut off: it was that fast at most
    s_rate = rate ? rate : 1;
    s_rateAt = plNow();
}

static SsResult sendPack(uint64_t tid, SsGameState *g, uint32_t parent, const char *tmp, const PackInfo *info, uint32_t saved)
{
    char path[192], t[17], d[65];
    int status;
    PlFile f;
    uint32_t size;
    ssFormatTid(tid, t);
    toHex(info->digest, 32, d);
    snprintf(path, sizeof(path), "/v1/save/%s?parent=%lu&digest=%s&saved=%lu&now=%lu", t, (unsigned long)parent, d,
             (unsigned long)saved, (unsigned long)plNow());
    if (!plOpenRead(tmp, &f, &size)) return SS_ERR_IO;
    SsReq q = {.method = "POST", .path = path, .file = f, .len = size, .maxReply = 64};
    memcpy(q.sha, info->sha, 32);
    uint32_t since = plNow(), secs = sendSecs(size);
    s_sendEnds = secs ? since + secs : 0;
    doing(DOING_UP, size);
    lightOn();
    SsResult r = ssRequest(&s_ses, &q, &status);
    sent(size, plNow() - since, r == SS_OK && status != 200 ? SS_ERR_SERVER : r);
    plClose(f);
    plDelete(tmp);
    if (r != SS_OK) return r;
    if (status == 409) { g->status = ST_CONFLICT; return SS_OK; } // another console got there first
    if (status != 200) return SS_ERR_SERVER;
    g->base = g->remote = parent + 1;
    g->device[0] = '\0';
    memcpy(g->digest, info->digest, 32);
    g->status = ST_OK;
    moved();
    plLog("%s: subida la version %lu (%lu KB en %lu s)", t, (unsigned long)g->base, (unsigned long)(size / 1024), (unsigned long)(plNow() - since));
    return SS_OK;
}

// When the save is from, to compare it with the ones on other consoles.
static uint32_t savedAt(uint64_t tid)
{
    uint32_t file = plSaveTime(tid), played = plPlayed(tid);
    return played > file ? played : file;
}

static SsResult upload(uint64_t tid, SsGameState *g, uint32_t parent, const char *tmp, uint32_t size)
{
    PackInfo info;
    if (!goodMoment(tid, size, true)) return SS_OK; // it stays as ST_UPLOAD
    PlStatus st = packCreate(tid, tmp, &info);
    if (st != PL_OK) return st == PL_BUSY ? SS_CANCELLED : SS_ERR_SAVE;
    return sendPack(tid, g, parent, tmp, &info, savedAt(tid));
}

// Unopened games already known to be impossible: don't download the package again.
static uint64_t s_cant[16];
static uint32_t s_cantCount;

static bool cantCreate(uint64_t tid)
{
    for (uint32_t i = 0; i < s_cantCount && i < 16; i++) if (s_cant[i] == tid) return true;
    return false;
}

static SsResult download(uint64_t tid, SsGameState *g, const Remote *rem, const char *tmp, bool create)
{
    char path[64], t[17];
    PackInfo info;
    int status;
    FileSink sink = {0};
    ssFormatTid(tid, t);
    snprintf(path, sizeof(path), "/v1/save/%s/%lu", t, (unsigned long)rem->version);
    if (!goodMoment(tid, rem->size, false)) return SS_CANCELLED; // it wouldn't make it: no use in making anyone wait
    if (!plOpenWrite(tmp, &sink.f)) return SS_ERR_IO;
    uint32_t since = plNow();
    doing(DOING_DOWN, rem->size);
    lightOn();
    SsReq q = {.method = "GET", .path = path, .text = "", .maxReply = MAX_PACK, .sink = toFile, .ctx = &sink};
    SsResult r = ssRequest(&s_ses, &q, &status);
    uint32_t took = plNow() - since;
    if (sink.off >= RATE_MIN && took < 3600 && (r == SS_OK || took >= 8)) { s_down = sink.off / (took ? took : 1); s_downAt = plNow(); }
    if (!plClose(sink.f) && r == SS_OK) r = SS_ERR_IO;
    if (r == SS_OK && status != 200) r = SS_ERR_SERVER;
    if (r == SS_OK && (!packCheck(tid, tmp, &info) || memcmp(info.digest, rem->digest, 32) != 0)) r = SS_ERR_PROTO;
    if (r == SS_OK) {
        PlFormat f = info.format;
        // Uploaded without dimensions: leave some slack for whatever the game wants to add.
        if (!f.files) f = (PlFormat){info.dirs * 2 + 16, info.files * 2 + 32, false};
        PlStatus st = restore(tid, g, tmp, rem->digest, create ? &f : NULL);
        if (create && st == PL_NOSAVE) s_cant[s_cantCount++ % 16] = tid;
        r = st == PL_OK || (create && st == PL_NOSAVE) ? SS_OK : st == PL_BUSY ? SS_CANCELLED : SS_ERR_SAVE;
        if (st == PL_OK) {
            g->base = rem->version;
            memcpy(g->digest, rem->digest, 32);
            g->status = ST_OK;
            plLog("%s: bajada la version %lu de %s (copia previa: %lu)", t, (unsigned long)rem->version,
                  rem->device[0] ? rem->device : "?", (unsigned long)g->backups);
            moved();
        }
    }
    // If restore.txt is still there, this package is still needed.
    if (!plExists(SS_JOURNAL_FILE)) plDelete(tmp);
    return r;
}

// What the user asked for in the app: "cloud", "local <version>" or "undo".
typedef enum { REQ_NONE, REQ_CLOUD, REQ_LOCAL, REQ_UNDO } Request;

static Request readRequest(const char *path, uint32_t *version)
{
    char buf[32], w[12];
    uint32_t len;
    const char *p = buf;
    if (readText(path, buf, sizeof(buf), &len) != RD_OK || !ssWord(&p, buf + len, w, sizeof(w))) return REQ_NONE;
    if (strcmp(w, "undo") == 0) return REQ_UNDO;
    if (!ssNumber(&p, buf + len, version)) return REQ_NONE;
    return strcmp(w, "cloud") == 0 ? REQ_CLOUD : strcmp(w, "local") == 0 ? REQ_LOCAL : REQ_NONE;
}

static SsResult undo(uint64_t tid, SsGameState *g)
{
    char bak[80];
    PackInfo info;
    backupPath(bak, sizeof(bak), tid, g->backups);
    if (g->backups == 0 || !packCheck(tid, bak, &info)) return SS_ERR_SAVE;
    PlStatus st = restore(tid, g, bak, info.digest, NULL);
    if (st == PL_OK) plLog("%08lX: se ha vuelto a la copia anterior", (unsigned long)(uint32_t)tid);
    return st == PL_OK ? SS_OK : st == PL_BUSY ? SS_CANCELLED : SS_ERR_SAVE;
}

// Saves already checked at this version. They can't change while no application is
// opened, so there is no need to read them in full every time.
static struct { uint64_t tid; uint32_t version; } s_clean[SS_MAX_GAMES];
static uint32_t s_cleanCount, s_cleanEpoch;

static bool isClean(uint64_t tid, uint32_t version)
{
    if (s_cleanEpoch != plAppEpoch()) { s_cleanCount = 0; s_cleanEpoch = plAppEpoch(); }
    for (uint32_t i = 0; i < s_cleanCount; i++)
        if (s_clean[i].tid == tid) return s_clean[i].version == version;
    return false;
}

static void markClean(uint64_t tid, uint32_t version, uint32_t epoch)
{
    if (epoch != plAppEpoch() || epoch != s_cleanEpoch) return; // something was opened in the meantime
    uint32_t i = 0;
    while (i < s_cleanCount && s_clean[i].tid != tid) i++;
    if (i == SS_MAX_GAMES) return;
    s_clean[i].tid = tid;
    s_clean[i].version = version;
    if (i == s_cleanCount) s_cleanCount++;
}

static SsResult syncGame(const Remote *rem)
{
    char tmp[64], reqPath[64];
    SsGameState g, before;
    PackInfo local;
    SsResult r = SS_OK;
    uint32_t seen = 0;
    uint64_t tid = rem->tid;
    if (!loadState(tid, &g)) return SS_ERR_IO;
    before = g;
    ssGamePath(tmp, sizeof(tmp), SS_TMP_DIR, tid, ".sspk");
    ssGamePath(reqPath, sizeof(reqPath), SS_REQ_DIR, tid, ".txt");
    Request req = readRequest(reqPath, &seen);
    bool clean = isClean(tid, rem->version);
    uint32_t epoch = plAppEpoch();
    if (clean && req == REQ_NONE && g.status == ST_OK && g.base == rem->version) return SS_OK;
    doing(DOING_LOOK, 0);
    g_ssNow.tid = (uint32_t)tid;

    g.remote = rem->version;
    strcpy(g.device, rem->device);

    if (req == REQ_UNDO) {
        r = undo(tid, &g);
        if (r == SS_CANCELLED) return r;
        plDelete(reqPath);
        if (r != SS_OK) { g.status = ST_ERROR; saveState(tid, &g); return r; }
    }

    PlStatus st = packCreate(tid, NULL, &local);
    if (st == PL_BUSY) return SS_CANCELLED;
    if (st == PL_NOSAVE) {
        char name[82];
        g.status = rem->version ? ST_NOSAVE : ST_NONE;
        // The game is installed but has never been opened: leave the save in place for it.
        if (rem->version && plCanWrite() && !cantCreate(tid) && plTitleName(tid, name, sizeof(name))) {
            r = download(tid, &g, rem, tmp, true);
            if (r == SS_ERR_SAVE) g.status = ST_ERROR;
            if (g.status == ST_OK) plDelete(reqPath);
            if (g.status == ST_NOSAVE && r == SS_OK && before.status != ST_NOSAVE) plNews(tid, PL_NEWS_OPEN);
        }
        if (memcmp(&g, &before, sizeof(g)) != 0 && !saveState(tid, &g) && r == SS_OK) r = SS_ERR_IO;
        if (r == SS_OK && g.status == ST_OK) markClean(tid, g.base, epoch);
        return r;
    }
    if (st != PL_OK) { g.status = ST_ERROR; saveState(tid, &g); return SS_ERR_SAVE; }

    bool sameAsCloud = rem->version && memcmp(local.digest, rem->digest, 32) == 0;
    bool untouched = g.base && memcmp(local.digest, g.digest, 32) == 0;
    // A save that has become empty may be a game that erased it because of an
    // error. It is never uploaded over a good one on its own.
    bool emptied = local.files == 0 && rem->version;
    // And if it was never synced, the game has only prepared the space: there is nothing
    // here to lose or upload, whatever the app says.
    bool blank = local.files == 0 && !g.base;
    // The user's answer only applies to the version they were shown.
    bool answer = rem->version == seen;

    if (sameAsCloud) {
        g.base = rem->version;
        memcpy(g.digest, rem->digest, 32);
        g.status = ST_OK;
    } else if (rem->version == 0) {
        if (local.files == 0) g.status = ST_NONE;
        else { g.status = ST_UPLOAD; r = upload(tid, &g, 0, tmp, local.size); }
    } else if (!blank && ((req == REQ_LOCAL && answer) || (g.base == rem->version && !untouched && !emptied))) {
        g.status = ST_UPLOAD;
        r = upload(tid, &g, rem->version, tmp, local.size);
    } else if (blank || (req == REQ_CLOUD && answer) || (g.base && g.base < rem->version && untouched)) {
        g.status = ST_DOWNLOAD;
        // Without write permission nothing is downloaded: the app says so and that's it.
        if (plCanWrite()) r = download(tid, &g, rem, tmp, false);
        if (r == SS_ERR_SAVE) g.status = ST_ERROR;
    } else g.status = before.status == ST_NOSAVE || before.status == ST_FRESH ? ST_FRESH : ST_CONFLICT;

    if ((req == REQ_LOCAL || req == REQ_CLOUD) && ((r == SS_OK && g.status != ST_DOWNLOAD && g.status != ST_UPLOAD) || !answer)) plDelete(reqPath);
    if (ssIsConflict(g.status) && !ssIsConflict(before.status)) {
        plNews(tid, PL_NEWS_CHOOSE);
        plLog("%08lX: CONFLICTO, decide en la app (aqui %lu, nube %lu)", (unsigned long)(uint32_t)tid,
              (unsigned long)g.base, (unsigned long)rem->version);
    }
    if (memcmp(&g, &before, sizeof(g)) != 0 && !saveState(tid, &g) && r == SS_OK) r = SS_ERR_IO;
    if (r == SS_OK && g.status == ST_OK && g.base) markClean(tid, g.base, epoch);
    return r;
}

static SsResult syncAll(uint64_t only, bool *pending)
{
    uint32_t len;
    *pending = true;
    SsResult rec = ssRecover();
    if (rec == SS_CANCELLED) return rec;
    ReadRes rd = readText(SS_CONFIG_FILE, s_text, sizeof(s_text), &len);
    if (rd == RD_ERROR) return SS_ERR_IO;
    if (rd == RD_MISSING || !ssConfigParse(&s_cfg, s_text, len)) { *pending = false; return SS_NOT_PAIRED; }

    if (!plNetUp()) { plNetDown(); return SS_OFFLINE; }
    SsResult r = ssHello(&s_ses, &s_cfg);
    static bool told;
    if (r == SS_ERR_AUTH && !told) plNews(0, PL_NEWS_PAIR);
    if (r == SS_OK || r == SS_ERR_AUTH) told = r != SS_OK;
    if (r == SS_OK) plServerAlive();
    if (r == SS_OK) r = syncList();
    bool stop = r != SS_OK, left = false;
    s_later = false;
    for (uint32_t i = 0; !stop && i < s_remoteCount; i++) {
        if (only && s_remote[i].tid != only) continue;
        if (!plTimeFor(0, true) && !plTimeFor(0, false)) { r = SS_CANCELLED; stop = true; break; } // a game has been opened
        SsResult tired = only ? SS_OK : plTired(s_remote[i].tid, s_remote[i].version);
        if (tired != SS_OK) { if (r == SS_OK) r = tired; left = true; continue; }
        SsResult one = syncGame(&s_remote[i]);
        if (one != SS_CANCELLED && one != SS_ERR_NET && one != SS_ERR_AUTH) plOutcome(s_remote[i].tid, s_remote[i].version, one);
        if (g_ssNow.tid) { // there was something to look at
            SsGameState g;
            bool bad = one != SS_OK && one != SS_CANCELLED && one != SS_ERR_NET;
            finished(s_remote[i].tid, bad || !loadState(s_remote[i].tid, &g) ? ST_ERROR : g.status);
            g_ssNow.tid = 0;
        }
        if (one == SS_OK) continue;
        left = true;
        r = one;
        plLog("%08lX: %s", (unsigned long)(uint32_t)s_remote[i].tid, ssResultText(one));
        // A network error or an interruption affects all of them; anything else, only that game.
        // (A busy save also gives SS_CANCELLED, and must not hold back the others.)
        stop = one == SS_ERR_NET || one == SS_ERR_AUTH || plCancelled();
    }
    ssClose();
    plNetDown();
    *pending = stop || left || s_later;
    return r;
}

SsResult ssSync(uint64_t only, bool *pending) { return lightOut(syncAll(only, pending)); }

static SsResult sendLive(uint64_t tid, SsGameState *g, const char *tmp, const PackInfo *info, SsLive *what)
{
    if (!plNetUp()) { plNetDown(); return SS_OFFLINE; }
    SsResult r = ssHello(&s_ses, &s_cfg);
    if (r == SS_OK) r = syncList();
    if (r == SS_OK) {
        const Remote *rem = NULL;
        for (uint32_t i = 0; i < s_remoteCount; i++) if (s_remote[i].tid == tid) rem = &s_remote[i];
        *what = LIVE_LATER;
        if (rem && rem->version == g->base) {
            r = sendPack(tid, g, rem->version, tmp, info, savedAt(tid));
            // If another console got there first (g->status), nothing is written down: it is
            // sorted out when the game closes.
            if (r == SS_OK && g->status == ST_OK) {
                *what = LIVE_UPLOADED;
                if (!saveState(tid, g)) r = SS_ERR_IO;
            }
        }
    }
    ssClose();
    plNetDown();
    return r;
}

static SsResult live(uint64_t tid, bool paused, SsLive *what)
{
    char tmp[64];
    uint32_t len;
    SsGameState g;
    PackInfo info, again;
    *what = LIVE_LATER;
    if (plExists(SS_JOURNAL_FILE)) return SS_OK; // a write was left halfway: that comes first
    ReadRes rd = readText(SS_CONFIG_FILE, s_text, sizeof(s_text), &len);
    if (rd == RD_ERROR) return SS_ERR_IO;
    if (rd == RD_MISSING || !ssConfigParse(&s_cfg, s_text, len)) return SS_NOT_PAIRED;
    if (!loadState(tid, &g)) return SS_ERR_IO;

    // Opened only once and as briefly as possible: the game may want to save at any moment.
    ssGamePath(tmp, sizeof(tmp), SS_TMP_DIR, tid, ".sspk");
    PlStatus st = packCreate(tid, tmp, &info);
    if (st != PL_OK) { *what = LIVE_UNREADABLE; return st == PL_BUSY ? SS_CANCELLED : SS_ERR_SAVE; }
    SsResult r = SS_OK;
    if (g.base && memcmp(info.digest, g.digest, 32) == 0) *what = LIVE_SAME;
    else if (info.files) {
        // The game may have been saving meanwhile: it only counts if it reads the same twice.
        st = paused ? PL_OK : packCreate(tid, NULL, &again);
        if (st != PL_OK) { *what = LIVE_UNREADABLE; r = st == PL_BUSY ? SS_CANCELLED : SS_ERR_SAVE; }
        else if (!paused && memcmp(info.digest, again.digest, 32) != 0) *what = LIVE_MOVING;
        else if (!goodMoment(tid, info.size, true)) *what = LIVE_SLOW;
        else r = sendLive(tid, &g, tmp, &info, what);
    }
    if (plExists(tmp)) plDelete(tmp);
    return r;
}

SsResult ssLive(uint64_t tid, bool paused, SsLive *what) { return lightOut(live(tid, paused, what)); }

#ifdef SS_PC
SsResult ssPut(uint64_t tid, const char *pack)
{
    SsGameState g;
    PackInfo info;
    if (!loadState(tid, &g)) return SS_ERR_IO;
    if (!packCheck(tid, pack, &info) || !info.files) return SS_ERR_SAVE;
    PlFormat f = info.format;
    if (!f.files) f = (PlFormat){info.dirs * 2 + 16, info.files * 2 + 32, false};
    PlStatus st = restore(tid, &g, pack, info.digest, plSaveUnused(tid) ? &f : NULL);
    if (st == PL_OK) plLog("%08lX: importada", (unsigned long)(uint32_t)tid);
    return st == PL_OK ? SS_OK : st == PL_BUSY ? SS_CANCELLED : SS_ERR_SAVE;
}
#endif
