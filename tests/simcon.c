// A simulated console on the command line; driven by tests/test_sync.py.
//   simcon pair ADDRESS CODE NAME | simcon sync [TID] | simcon live TID [paused] | simcon recover | simcon api METHOD PATH
// Exits with the SsResult number (+100 if something is pending).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../common/engine.h"
#include "../common/github.h"
#include "../common/luma.h"
#include "../common/plat.h"
#ifdef ICONDB
#include "../app/source/icondb.h"
#include "../app/source/report.h"
#include <sys/stat.h>
#include <unistd.h>
#include "../app/source/update.h"

// Installing a .cia leaves it in installed.cia.
static FILE *s_cia;
static bool s_launcher;
bool envIsHomebrew(void) { return s_launcher; }
Result AM_StartCiaInstall(int media, Handle *cia) { *cia = (Handle)media; return (s_cia = fopen("installing.cia", "wb")) ? 0 : -1; }
Result AM_FinishCiaInstall(Handle cia) { (void)cia; fclose(s_cia); return rename("installing.cia", "installed.cia"); }
Result AM_CancelCIAInstall(Handle cia) { (void)cia; fclose(s_cia); return remove("installing.cia"); }
Result FSFILE_Write(Handle f, u32 *put, u64 off, const void *b, u32 len, u32 flags)
{
    (void)f; (void)flags;
    *put = ftell(s_cia) == (long)off ? (u32)fwrite(b, 1, len, s_cia) : 0;
    return 0;
}
#endif

int simWrites(void);

static bool save(const char *path, const char *s, size_t n)
{
    PlFile f;
    return plOpenWrite(path, &f) && plWrite(f, 0, s, (uint32_t)n) && plClose(f);
}

static char s_mem[262144];
static uint32_t s_memLen;
static bool toMem(void *ctx, const void *d, uint32_t n) { (void)ctx; memcpy(s_mem + s_memLen, d, n); s_memLen += n; return true; }

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IONBF, 0);
    if (getenv("SIM_GITHUB")) { g_ghApi = g_ghWeb = "127.0.0.1"; g_ghPort = (uint16_t)atoi(getenv("SIM_GITHUB")); g_ghKind = NET_PLAIN; }
    if (argc >= 3 && !strncmp(argv[1], "github", 6)) { // github NAME [REPO]: sign in, choose and register; github-todo NAME
        bool all = !strcmp(argv[1], "github-todo");
        int status = 200;
        static GhLogin l;
        static GhRepo repos[30];
        GhAnswer a = GH_WAIT;
        SsConfig c, old;
        PlFile f;
        char buf[512];
        uint32_t n = 0, pick = 0;
        bool had = plOpenRead(SS_CONFIG_FILE, &f, &n) && n < sizeof(buf) && plRead(f, 0, buf, n) && plClose(f) && ssConfigParse(&old, buf, n);
        SsResult r = ghLoginStart(all ? "Ov23prueba" : "Iv23prueba", all ? "repo" : NULL, &l);
        for (int i = 0; r == SS_OK && a == GH_WAIT && i < 9; i++) r = ghLoginPoll(&l, &a);
        if (r == SS_OK && a != GH_YES) return 40 + (int)a;
        if (r == SS_OK && all) { r = ghAuto(had ? old.repo : "", &repos[0], &status); n = 1; }
        else if (r == SS_OK) r = ghRepos(repos, 30, &n);
        if (r != SS_OK) return r;
        if (status != 200) return 51;
        if (all && !repos[0].closed) return 52;
        for (uint32_t i = 0; i < n; i++) printf("REPO %s %s %d\n", repos[i].name, repos[i].branch, repos[i].closed);
        if (!n) return 50;
        for (uint32_t i = 0; argc > 3 && i < n; i++) if (!strcmp(repos[i].name, argv[3])) pick = i;
        r = ghJoin(&repos[pick], argv[2], had ? &old : NULL, &c);
        ssClose();
        if (r != SS_OK) return r;
        return save(SS_CONFIG_FILE, buf, ssConfigFormat(&c, buf, sizeof(buf))) ? 0 : SS_ERR_IO;
    }
    if (argc == 3 && !strcmp(argv[1], "tls")) { // does it trust this site? "tls HOST:PORT"
        char host[80];
        snprintf(host, sizeof(host), "%s", argv[2]);
        char *colon = strchr(host, ':');
        *colon = '\0';
        SsResult r = netOpen(host, (uint16_t)atoi(colon + 1), NET_TLS_CHECK);
        printf("%s wrong time %d\n", netFailed(), netClockWrong());
        netClose();
        return r;
    }
    if (argc == 5 && !strcmp(argv[1], "pair")) {
        SsConfig c;
        char buf[512];
        SsResult r = ssPair(argv[2], argv[3], argv[4], &c);
        if (r != SS_OK) return r;
        return save(SS_CONFIG_FILE, buf, ssConfigFormat(&c, buf, sizeof(buf))) ? 0 : SS_ERR_IO;
    }
    if (argc >= 4 && !strcmp(argv[1], "api")) { // a single signed request, as the app does; the body, from a file
        SsConfig c;
        SsSession ses;
        PlFile f;
        char buf[512];
        uint32_t n;
        int status;
        if (!plOpenRead(SS_CONFIG_FILE, &f, &n) || n > sizeof(buf) || !plRead(f, 0, buf, n) || !plClose(f) ||
            !ssConfigParse(&c, buf, n)) return SS_NOT_PAIRED;
        SsReq q = {.method = argv[2], .path = argv[3], .text = "", .maxReply = sizeof(s_mem), .sink = toMem};
        static char body[262144];
        FILE *in = argc == 5 ? fopen(argv[4], "rb") : NULL;
        if (in) { q.text = body; q.len = (uint32_t)fread(body, 1, sizeof(body), in); fclose(in); }
        SsResult r = ssHello(&ses, &c);
        if (r == SS_OK) r = ssRequest(&ses, &q, &status);
        ssClose();
        if (r == SS_OK) { printf("%d\n", status); fwrite(s_mem, 1, s_memLen, stdout); }
        return r;
    }
#ifdef ICONDB
    if (argc == 3 && !strcmp(argv[1], "report")) { // report ABOUT: prints the status and the number
        static char b[2048];
        SsConfig c;
        PlFile f;
        uint32_t n, number;
        int status = 0;
        if (!plOpenRead(SS_CONFIG_FILE, &f, &n) || n > sizeof(b) || !plRead(f, 0, b, n) || !ssConfigParse(&c, b, n)) return SS_NOT_PAIRED;
        plClose(f);
        SsResult r = reportSend(&c, argv[2], "none", &status, &number);
        printf("report %d %lu\n", status, (unsigned long)number);
        return r;
    }
    if (argc == 3 && !strcmp(argv[1], "update")) { // update cia|3dsx: looks for a new version and changes to it
        int status = 0;
        if (chdir(getenv("SIM_ROOT")) != 0 || (symlink(".", "sdmc:") != 0 && access("sdmc:", F_OK) != 0)) return SS_ERR_IO;
        s_launcher = !strcmp(argv[2], "3dsx");
        updateInit("sdmc:/3ds/Resume.3dsx");
        SsResult r = updateLook(&status);
        printf("look %d %d %s.\n", (int)r, status, g_newVersion);
        if (r != SS_OK || !g_newVersion[0]) return r;
        r = updateGet(&status);
        updateFinish();
        printf("get %d %lu\n", status, (unsigned long)g_upDone);
        return r;
    }
    if (argc >= 5 && !strcmp(argv[1], "dbicon")) { // dbicon LIST OUT TID...: each public icon, as status and pixels
        FILE *out = fopen(argv[3], "wb");
        SsResult r = dbLoad(argv[2]) && out ? SS_OK : SS_ERR_IO;
        for (int i = 4; r == SS_OK && i < argc; i++) {
            static uint16_t px[48 * 48];
            uint64_t tid = 0;
            int status = 0;
            ssParseTid(argv[i], strlen(argv[i]), &tid);
            r = dbIcon(tid, px, &status);
            if (r != SS_OK) break;
            printf("%d\n", status);
            if (status == 200) fwrite(px, 1, sizeof(px), out);
        }
        dbClose();
        if (out) fclose(out);
        return r;
    }
#endif
    if (argc == 2 && !strcmp(argv[1], "luma")) { // the weekly look for a new Luma, twice: the second one must not ask
        lumaWatch();
        lumaWatch();
        printf("LAST %08lX\n", (unsigned long)lumaLast());
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "recover")) return ssRecover();
    if (argc >= 3 && !strcmp(argv[1], "live")) { // with the game open: only reads the save
        uint64_t tid;
        SsLive what;
        ssParseTid(argv[2], strlen(argv[2]), &tid);
        SsResult r = ssLive(tid, argc > 3, &what);
        printf("LIVE %d\n", (int)what);
        return (int)r;
    }
    if (argc >= 2 && !strcmp(argv[1], "sync")) {
        uint64_t tid = 0;
        bool pending;
        if (argc == 3) ssParseTid(argv[2], strlen(argv[2]), &tid);
        SsResult r = ssSync(tid, &pending);
        if (getenv("SIM_AGAIN")) r = ssSync(tid, &pending); // the second pass must not read anything
        if (getenv("SIM_TRACE")) for (uint32_t i = g_ssNow.fin > 8 ? g_ssNow.fin - 8 : 0; i < g_ssNow.fin; i++) printf("DID %08lX %c\n", (unsigned long)g_ssNow.last[i % 8].tid, (int)g_ssNow.last[i % 8].status);
        if (getenv("SIM_COUNT")) {
            FILE *f = fopen(getenv("SIM_COUNT"), "w");
            if (f) { fprintf(f, "%d", simWrites()); fclose(f); }
        }
        return (int)r + (pending ? 100 : 0);
    }
    return 99;
}
