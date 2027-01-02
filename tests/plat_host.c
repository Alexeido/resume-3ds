// Simulated console: the SD card is the SIM_ROOT folder, and each save SIM_ROOT/saves/<TID>/, unless the
// game keeps it in a folder of the SD card (common/folder.h).
// Writes go straight to the save, without an atomic commit: the worst case.
//   SIM_CRASH=n  power cut right before write n
//   SIM_FAIL=n   only write n fails
//   SIM_TIME=n   date of the saves
//   SIM_PLAYED=n when the game was last open; SIM_MOVING the game saves while its save is being read
//   SIM_NOFORMAT the console won't create saves; SIM_MISSING=<TID> not installed
//   SIM_ROOM=n   only uploads that take less than n seconds; SIM_ROOM_DOWN=n downloads
//   SIM_GITHUB=port  fake GitHub at 127.0.0.1 (tests/fake_github.py)
//   SIM_OFFLINE, SIM_BUSY=<TID>, SIM_COUNT=file (stores how many writes there were)
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "../common/folder.h"
#include "../common/plat.h"
#include "../common/savesync.h"

static int s_writes;
static long env(const char *k) { const char *v = getenv(k); return v ? atol(v) : 0; }

static bool step(void)
{
    s_writes++;
    if (env("SIM_CRASH") == s_writes) _exit(77);
    return env("SIM_FAIL") != s_writes;
}

int simWrites(void) { return s_writes; }

static const char *sd(const char *path)
{
    static char b[4][1024];
    static int i;
    i = (i + 1) % 4;
    snprintf(b[i], sizeof(b[i]), "%s%s", getenv("SIM_ROOT"), path);
    return b[i];
}

static const char *inSave(uint64_t tid, const uint16_t *p16)
{
    static char b[2048];
    char t[17];
    ssFormatTid(tid, t);
    const SsFolder *fold = ssFolder(tid);
    int n = snprintf(b, sizeof(b), fold ? "%s%s" : "%s/saves/%s", getenv("SIM_ROOT"), fold ? fold->root : t);
    for (; p16 && *p16; p16++) { // the basic plane is enough
        unsigned c = *p16;
        if (c < 0x80) b[n++] = (char)c;
        else if (c < 0x800) { b[n++] = (char)(0xC0 | c >> 6); b[n++] = (char)(0x80 | (c & 63)); }
        else { b[n++] = (char)(0xE0 | c >> 12); b[n++] = (char)(0x80 | (c >> 6 & 63)); b[n++] = (char)(0x80 | (c & 63)); }
    }
    b[n] = 0;
    return b;
}

bool plExists(const char *path) { return access(sd(path), F_OK) == 0; }
static bool openR(const char *p, PlFile *f, uint32_t *size)
{
    struct stat st;
    FILE *h = fopen(p, "rb");
    if (!h) return false;
    fstat(fileno(h), &st);
    if (size) *size = (uint32_t)st.st_size;
    *f = (PlFile)h;
    return true;
}
bool plOpenRead(const char *path, PlFile *f, uint32_t *size) { return openR(sd(path), f, size); }
bool plOpenWrite(const char *path, PlFile *f) { return step() && (*f = (PlFile)fopen(sd(path), "wb")) != 0; }
bool plRead(PlFile f, uint32_t off, void *buf, uint32_t len)
{
    return fseek((FILE *)f, off, SEEK_SET) == 0 && fread(buf, 1, len, (FILE *)f) == len;
}
bool plWrite(PlFile f, uint32_t off, const void *buf, uint32_t len)
{
    return step() && fseek((FILE *)f, off, SEEK_SET) == 0 && fwrite(buf, 1, len, (FILE *)f) == len && fflush((FILE *)f) == 0;
}
bool plClose(PlFile f) { return fclose((FILE *)f) == 0; }
bool plDelete(const char *path) { return step() && unlink(sd(path)) == 0; }
bool plRename(const char *a, const char *b)
{
    // As on the 3DS: deleting and renaming are two steps.
    if (!step()) return false;
    unlink(sd(b));
    if (getenv("SIM_GAP")) usleep((useconds_t)atoi(getenv("SIM_GAP")) * 1000); // a slow card
    return step() && rename(sd(a), sd(b)) == 0;
}

bool plCanWrite(void) { return !getenv("SIM_READONLY"); }
static uint64_t s_held;
PlStatus plHold(uint64_t tid)
{
    char t[17];
    ssFormatTid(tid, t);
    if (s_held) abort();
    if (getenv("SIM_READONLY") || (getenv("SIM_BUSY") && strcmp(getenv("SIM_BUSY"), t) == 0)) return PL_BUSY;
    s_held = tid;
    return PL_OK;
}
void plRelease(void) { if (!s_held) abort(); s_held = 0; }
PlStatus plSaveOpen(uint64_t tid, bool write, PlSave *s)
{
    char t[17];
    if ((write || plExists(SS_JOURNAL_FILE)) && s_held != tid) abort(); // always write with a reservation
    ssFormatTid(tid, t);
    if (getenv("SIM_BUSY") && strcmp(getenv("SIM_BUSY"), t) == 0) return PL_BUSY;
    if (access(inSave(tid, NULL), F_OK) != 0) return PL_NOSAVE;
    if (getenv("SIM_TRACE")) puts("READ");
    *s = tid;
    return PL_OK;
}
void plSaveClose(PlSave s)
{
    if (!getenv("SIM_MOVING")) return;
    unsetenv("SIM_MOVING");
    char p[2100];
    snprintf(p, sizeof(p), "%s/main", inSave(s, NULL));
    FILE *f = fopen(p, "ab");
    if (!f) abort();
    fputs("+", f);
    fclose(f);
}

static const char *formatPath(uint64_t tid)
{
    char t[17], p[64];
    ssFormatTid(tid, t);
    mkdir(sd("/format"), 0777);
    snprintf(p, sizeof(p), "/format/%s", t);
    return sd(p);
}
PlFormat plSaveFormat(PlSave s)
{
    unsigned d = 0, n = 0, dup = 0;
    FILE *f = fopen(formatPath(s), "r");
    if (f) { if (fscanf(f, "%u %u %u", &d, &n, &dup) != 3) n = 0; fclose(f); }
    return (PlFormat){d, n, dup};
}
bool plSaveUnused(uint64_t tid) { return access(inSave(tid, NULL), F_OK) != 0; }
PlStatus plSaveCreate(uint64_t tid, PlFormat f)
{
    if (s_held != tid) abort();
    if (getenv("SIM_NOFORMAT") || !plSaveUnused(tid) || !step()) return PL_NOSAVE;
    if (ssFolder(tid)) {
        char p[2048];
        strcpy(p, inSave(tid, NULL));
        for (char *c = p + strlen(getenv("SIM_ROOT")) + 1; *c; c++) if (*c == '/') { *c = 0; mkdir(p, 0777); *c = '/'; }
        return mkdir(p, 0777) == 0 ? PL_OK : PL_NOSAVE;
    }
    if (mkdir(inSave(tid, NULL), 0777) != 0) return PL_NOSAVE;
    FILE *o = fopen(formatPath(tid), "w");
    if (!o) abort();
    fprintf(o, "%u %u %u", f.dirs, f.files, f.dup);
    fclose(o);
    return PL_OK;
}
bool plSaveCommit(PlSave s) { (void)s; return step(); }

typedef struct { DIR *d; char path[2048]; } Dir;
bool plSaveDirOpen(PlSave s, const uint16_t *path, PlDir *d)
{
    Dir *x = malloc(sizeof(*x));
    strcpy(x->path, inSave(s, path));
    x->d = opendir(x->path);
    if (!x->d) { free(x); return false; }
    *d = (PlDir)x;
    return true;
}
int plSaveDirNext(PlDir d, PlDirEnt *e)
{
    Dir *x = (Dir *)d;
    struct dirent *r;
    struct stat st;
    char p[4096];
    do { r = readdir(x->d); if (!r) return 0; } while (!strcmp(r->d_name, ".") || !strcmp(r->d_name, ".."));
    snprintf(p, sizeof(p), "%s/%s", x->path, r->d_name);
    if (stat(p, &st) != 0) return -1;
    int n = 0;
    for (unsigned char *c = (unsigned char *)r->d_name; *c;) {
        if (*c < 0x80) e->name[n++] = *c++;
        else if (*c < 0xE0) { e->name[n++] = (uint16_t)((c[0] & 31) << 6 | (c[1] & 63)); c += 2; }
        else { e->name[n++] = (uint16_t)((c[0] & 15) << 12 | (c[1] & 63) << 6 | (c[2] & 63)); c += 3; }
    }
    e->name[n] = 0;
    e->isDir = S_ISDIR(st.st_mode);
    e->size = (uint32_t)st.st_size;
    return 1;
}
void plSaveDirClose(PlDir d) { closedir(((Dir *)d)->d); free((Dir *)d); }

bool plSaveFileOpen(PlSave s, const uint16_t *path, bool create, uint32_t size, PlFile *f)
{
    if (!create) return openR(inSave(s, path), f, NULL);
    if (!step()) return false;
    FILE *h = fopen(inSave(s, path), "wb");
    if (!h) return false;
    if (ftruncate(fileno(h), size) != 0) { fclose(h); return false; }
    *f = (PlFile)h;
    return true;
}
bool plSaveMkdir(PlSave s, const uint16_t *path) { return step() && mkdir(inSave(s, path), 0777) == 0; }

static bool rmTree(const char *p)
{
    DIR *d = opendir(p);
    struct dirent *r;
    if (!d) return unlink(p) == 0;
    while ((r = readdir(d))) {
        char c[4096];
        if (!strcmp(r->d_name, ".") || !strcmp(r->d_name, "..")) continue;
        snprintf(c, sizeof(c), "%s/%s", p, r->d_name);
        rmTree(c);
    }
    closedir(d);
    return rmdir(p) == 0;
}
bool plSaveRemove(PlSave s, const uint16_t *path, bool isDir) { (void)isDir; return step() && rmTree(inSave(s, path)); }

static const char *securePath(uint64_t tid)
{
    char t[17], p[64];
    ssFormatTid(tid, t);
    snprintf(p, sizeof(p), "/secure/%s", t);
    return sd(p);
}
bool plSecureGet(uint64_t tid, bool *has, uint64_t *value)
{
    FILE *f = fopen(securePath(tid), "rb");
    unsigned long long v = 0;
    if (ssFolder(tid)) abort(); // it has none
    *has = f && fscanf(f, "%llx", &v) == 1;
    *value = v;
    if (f) fclose(f);
    return true;
}
bool plSecureSet(uint64_t tid, bool has, uint64_t value)
{
    if (!step()) return false;
    if (ssFolder(tid)) abort();
    if (!has) { unlink(securePath(tid)); return true; }
    FILE *f = fopen(securePath(tid), "wb");
    if (!f) return false;
    fprintf(f, "%llx", (unsigned long long)value);
    return fclose(f) == 0;
}

bool plTitleName(uint64_t tid, char *out, uint32_t cap)
{
    char t[17];
    ssFormatTid(tid, t);
    if (getenv("SIM_MISSING") && strcmp(getenv("SIM_MISSING"), t) == 0) return false;
    snprintf(out, cap, "Juego ñ %u", (unsigned)(tid & 0xFFFFFF));
    return true;
}
bool plNetUp(void) { return !getenv("SIM_OFFLINE"); }
void plNetDown(void) {}
void plServerAlive(void) {}
SsResult plTired(uint64_t tid, uint32_t version) // SIM_TIRED=TID:VERSION
{
    char t[40], id[17];
    ssFormatTid(tid, id);
    snprintf(t, sizeof(t), "%s:%u", id, version);
    return getenv("SIM_TIRED") && strcmp(getenv("SIM_TIRED"), t) == 0 ? SS_ERR_SERVER : SS_OK;
}
void plOutcome(uint64_t tid, uint32_t version, SsResult r) { if (r != SS_OK) printf("TIRED %08X:%u %d\n", (unsigned)tid, version, r); }
uint32_t plAppEpoch(void) { return (uint32_t)env("SIM_EPOCH"); }
bool plTimeFor(uint32_t secs, bool up)
{
    const char *room = up ? "SIM_ROOM" : "SIM_ROOM_DOWN";
    return !getenv(room) || secs < (uint32_t)env(room);
}
bool plCancelled(void) { static int n; return env("SIM_CANCEL") && ++n >= env("SIM_CANCEL"); }
void plRandom(uint8_t out[32]) { if (getrandom(out, 32, 0) != 32) abort(); }
void plLog(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    putchar('\n');
}

uint32_t plNow(void) { return (uint32_t)time(NULL) + (uint32_t)env("SIM_CLOCK"); } // SIM_CLOCK: how many seconds it runs ahead
// SIM_TIME: by that same clock. SIM_AGO: how long ago it was.
uint32_t plSaveTime(uint64_t tid) { (void)tid; return getenv("SIM_AGO") ? plNow() - (uint32_t)env("SIM_AGO") : (uint32_t)env("SIM_TIME"); }
uint32_t plPlayed(uint64_t tid) { (void)tid; return (uint32_t)env("SIM_PLAYED"); }
void plNews(uint64_t tid, PlNewsKind kind) { if (getenv("SIM_TRACE")) printf(kind == PL_NEWS_LUMA ? "NEWS %d %08lX\n" : "NEWS %d\n", kind, (unsigned long)tid); }
void plMoved(void) { if (getenv("SIM_TRACE")) puts("LIGHT"); }
void plLight(PlLight what) { if (getenv("SIM_TRACE")) printf("GLOW %d\n", what); }
