// The engine with the real console layer (sysmodule/source/plat_3ds.c), as a .3dsx, to run
// it in an emulator against the server. Driven by tests/test_emu.py.
// Reads sdmc:/emu.txt: "pair ADDRESS CODE NAME" or "sync"; writes sdmc:/emu.out.
#include <3ds.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "engine.h"
#include "gate.h"
#include "github.h"
#include "plat.h"

u32 __ctru_heap_size = 0x400000, __ctru_linear_heap_size = 0x400000;
static FS_Archive s_sd;
static FILE *s_out;
static int s_taken;

FS_Archive gateSd(void) { return s_sd; }
bool gateCanWrite(void) { return true; }
bool gateTake(u64 tid, bool write) { (void)tid; (void)write; return ++s_taken == 1; }
void gateDrop(void) { s_taken--; }
bool gateCancelled(void) { return false; }
bool gateTimeFor(u32 secs, bool up) { (void)secs; (void)up; return true; }
void gateServerAlive(void) {}
SsResult gateTired(u64 tid, u32 version) { (void)tid; (void)version; return SS_OK; }
void gateOutcome(u64 tid, u32 version, SsResult r) { (void)tid; (void)version; (void)r; }
u32 gateEpoch(void) { return 0; }
u32 gatePlayed(u64 tid) { (void)tid; return 0; }
void logV(const char *fmt, va_list ap) { vfprintf(s_out, fmt, ap); fputc('\n', s_out); }
void logLine(const char *fmt, ...) { va_list ap; va_start(ap, fmt); logV(fmt, ap); va_end(ap); }

// How much stack the engine uses: the module's thread has 0x6000 bytes.
#define PAINT 0x5800
static __attribute__((noinline)) void paint(void)
{
    u32 a[PAINT / 4];
    for (u32 i = 0; i < PAINT / 4; i++) a[i] = 0x5AFE5AFE;
    __asm__ volatile("" : : "m"(a));
}
static __attribute__((noinline)) u32 used(void)
{
    u32 a[PAINT / 4], i = 0;
    __asm__ volatile("" : "=m"(a)); // left uninitialised on purpose: we read what the engine left behind
    while (i < PAINT / 4 && a[i] == 0x5AFE5AFE) i++;
    return PAINT - i * 4;
}

int main(void)
{
    char cmd[160] = "", w[4][64] = {{0}};
    gfxInitDefault();
    FILE *f = fopen("sdmc:/emu.txt", "r");
    s_out = fopen("sdmc:/emu.out", "w");
    if (f) { if (fgets(cmd, sizeof(cmd), f)) sscanf(cmd, "%63s %63s %63s %63s", w[0], w[1], w[2], w[3]); fclose(f); }
    int port = 0; // Fake GitHub on the PC
    if ((f = fopen("sdmc:/github.txt", "r"))) { if (fscanf(f, "%d", &port) != 1) port = 0; fclose(f); }
    if (port) { g_ghApi = g_ghWeb = "127.0.0.1"; g_ghPort = (u16)port; g_ghKind = NET_PLAIN; }
    FSUSER_OpenArchive(&s_sd, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""));
    int r = 99;
    bool pending = false;
    paint();
    if (!strcmp(w[0], "pair")) {
        SsConfig c;
        char buf[400];
        PlFile h;
        r = plNetUp() ? ssPair(w[1], w[2], w[3], &c) : SS_OFFLINE;
        plNetDown();
        size_t n = r == SS_OK ? ssConfigFormat(&c, buf, sizeof(buf)) : 0;
        if (n && !(plOpenWrite(SS_CONFIG_FILE, &h) && plWrite(h, 0, buf, n) && plClose(h))) r = SS_ERR_IO;
    } else if (!strcmp(w[0], "sync")) r = ssSync(0, &pending);
    u32 stack = used();
    if (!strcmp(w[0], "sync")) newsPost(true);
    fprintf(s_out, "END %d %d %d %lu\n", r, pending, s_taken, stack);
    fclose(s_out);
    while (aptMainLoop()) gspWaitForVBlank();
    gfxExit();
    return 0;
}
