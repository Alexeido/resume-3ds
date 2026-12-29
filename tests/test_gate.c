// Quien puede tocar cada partida y cuando, con reloj y pm simulados.
#define main sysmodule_main
#include "../sysmodule/source/main.c"
#undef main
#include <assert.h>

u64 mockTick = 1000 * SEC;
u32 mockCmd[64];
char *fake_heap_start, *fake_heap_end;
static u64 s_app; // juego abierto segun pm (0: ninguno)
static u32 s_pid = 1;
static u8 s_media = MEDIATYPE_SD;
static void (*s_during)(void);

Result svcSendSyncRequest(Handle h)
{
    (void)h;
    u32 id = mockCmd[0] >> 16;
    FS_ProgramInfo i = {.programId = s_app, .mediaType = s_media};
    assert(id == 0x100);
    mockCmd[0] = IPC_MakeHeader(id, 7, 0);
    mockCmd[1] = s_app ? 0 : 0x80000000u | RS_NOTFOUND << 21;
    memcpy(mockCmd + 2, &i, sizeof(i));
    mockCmd[6] = s_pid;
    return 0;
}
static SsResult s_result = SS_OK;
SsResult ssSync(uint64_t only, bool *pending) { (void)only; *pending = false; if (s_during) s_during(); return s_result; }
void newsPost(bool show) { (void)show; }
const char *ssResultText(SsResult r) { (void)r; return ""; }
bool ssConfigParse(SsConfig *c, const char *t, size_t n) { (void)c; (void)t; (void)n; return true; }
Result srvInit(void) { return 0; } void srvExit(void) {} Result fsInit(void) { return 0; } void fsExit(void) {} void svcExitProcess(void) {}
Result svcSignalEvent(Handle h) { (void)h; return 0; } Result svcCreateEvent(Handle *h, int t) { (void)h; (void)t; return 0; }
void svcSleepThread(s64 n) { (void)n; } Result svcWaitSynchronization(Handle h, s64 n) { (void)h; (void)n; return 0; }
Result svcCloseHandle(Handle h) { (void)h; return 0; } Result svcGetSystemInfo(s64 *o, u32 a, s32 b) { (void)a; (void)b; *o = 0; return 0; }
Result svcReplyAndReceive(s32 *i, const Handle *h, s32 n, Handle r) { (void)i; (void)h; (void)n; (void)r; return -1; }
Result svcAcceptSession(Handle *s, Handle p) { (void)s; (void)p; return -1; }
Result svcCreatePort(Handle *s, Handle *c, const char *n, s32 m) { (void)s; (void)c; (void)n; (void)m; return -1; }
Result srvGetServiceHandle(Handle *h, const char *n) { (void)n; *h = 1; return 0; } void srvSetBlockingPolicy(bool b) { (void)b; }
Result srvSubscribe(u32 i) { (void)i; return 0; } Result srvReceiveNotification(u32 *i) { (void)i; return -1; } Result srvEnableNotification(Handle *h) { (void)h; return 0; }
u64 osGetTime(void) { return 0; } u32 osGetMemRegionFree(int r) { (void)r; return 0; }
Thread threadCreate(void (*f)(void *), void *a, size_t s, int p, int c, bool d) { (void)f; (void)a; (void)s; (void)p; (void)c; (void)d; return 0; }
Result threadJoin(Thread t, u64 n) { (void)t; (void)n; return 0; } FS_Path fsMakePath(int t, const void *p) { return (FS_Path){t, 0, p}; }
// La SD: solo existe games.txt.
Result FSUSER_OpenFile(Handle *h, FS_Archive a, FS_Path p, u32 f, u32 at) { (void)a; (void)at; *h = 7; return f == FS_OPEN_READ && !strcmp(p.data, SS_GAMES_FILE) ? 0 : -1; }
Result FSFILE_Read(Handle h, u32 *g, u64 o, void *b, u32 n) { (void)h; (void)o; (void)n; memcpy(b, "0004000000010100\n0004000000010200\n", 34); *g = 34; return 0; }
Result FSFILE_Close(Handle h) { (void)h; return 0; } Result FSFILE_Write(Handle h, u32 *g, u64 o, const void *b, u32 n, u32 f) { (void)h; (void)g; (void)o; (void)b; (void)n; (void)f; return 0; }
Result FSFILE_GetSize(Handle h, u64 *n) { (void)h; *n = 0; return 0; } Result FSUSER_DeleteFile(FS_Archive a, FS_Path p) { (void)a; (void)p; return 0; }
Result FSUSER_RenameFile(FS_Archive a, FS_Path p, FS_Archive b, FS_Path q) { (void)a; (void)p; (void)b; (void)q; return 0; }
Result FSUSER_CreateDirectory(FS_Archive a, FS_Path p, u32 x) { (void)a; (void)p; (void)x; return 0; } Result FSUSER_OpenArchive(FS_Archive *a, int i, FS_Path p) { (void)a; (void)i; (void)p; return 0; }
Result FSUSER_CloseArchive(FS_Archive a) { (void)a; return 0; }

#define A 0x0004000000010100ULL
#define B 0x0004000000010200ULL
#define X 0x0004000000099900ULL // no elegido

static u32 ask(u64 tid)
{
    bool app = false;
    mockCmd[0] = IPC_MakeHeader(SS_CMD_PRELAUNCH, 2, 0);
    mockCmd[1] = (u32)tid; mockCmd[2] = (u32)(tid >> 32);
    handleCommand(&app);
    assert(mockCmd[1] == 0);
    return mockCmd[2];
}
// pm repregunta cada 100 ms; devuelve la ultima respuesta.
static u32 askFor(u64 tid, u32 secs)
{
    u32 r = 1;
    for (u32 i = 0; i < secs * 10 && r; i++) { mockTick += SEC / 10; r = ask(tid); }
    return r;
}
static void appear(u64 tid) { s_app = tid; s_pid++; refreshRunning("t"); }
static void run(void) { g_pre.state = PRE_RUNNING; doSync(OP_PRE, g_pre.tid); if (g_pre.state == PRE_RUNNING) g_pre.state = PRE_DONE; }

static void normalPre(void)
{
    assert(gateCanWrite() && !gateCancelled());
    assert(gateTake(A, true));
    assert(ask(A) == 1);
    // la escritura se alarga mas que el plazo:
    assert(askFor(A, 30) == 1);     // el juego sigue esperando
    gateDrop();
    assert(gateCancelled());        // y ya no se empieza nada mas
    assert(!gateTake(A, true) && !gateTake(A, false));
}
static void slowPre(void)
{
    assert(askFor(A, 4) == 1);
    assert(askFor(A, 2) == 0);      // la red no contesta: el juego arranca igual
    assert(gateCancelled() && !gateTake(A, true) && !gateTake(A, false));
}
static void alivePre(void)
{
    assert(askFor(A, 4) == 1);
    gateServerAlive();              // contesta: se le deja mas tiempo para bajar la partida
    assert(askFor(A, 10) == 1 && !gateCancelled());
    assert(askFor(A, 2) == 0 && gateCancelled());
}
static void idleAsked(void)
{
    assert(gateTake(B, true));
    assert(!gateCancelled());
    assert(ask(A) == 1);            // piden abrir otro juego: dejar lo que se hacia
    assert(gateCancelled());
    gateDrop();
}
static void idleNoWrite(void) { assert(!gateCanWrite() && !gateTake(A, true)); assert(gateTake(A, false)); gateDrop(); }
static void idleQuiet(void) { assert(!gateCanWrite() && !gateTake(A, false)); }

int main(void)
{
    g_hook = true;
    reloadList();

    assert(ask(X) == 0);                                  // no elegido: sin espera
    appear(X); assert(g_run.active);
    s_app = 0; refreshRunning("t"); assert(!g_run.active);

    assert(ask(A) == 1);                                  // elegido: espera a que se ponga al dia
    g_pre.state = PRE_RUNNING; doSync(OP_PRE, A); g_pre.state = PRE_DONE;
    assert(ask(A) == 0);
    assert(!gateTake(A, false) && !gateTake(A, true));    // con permiso para abrirse: intocable
    assert(gateTake(B, false)); gateDrop();
    appear(A); assert(!gateTake(A, false));               // abierto: intocable
    assert(gateTake(B, true)); gateDrop();
    s_app = 0; g_nextSync = mockTick + IDLE_SYNC; refreshRunning("t");
    assert(g_nextSync <= mockTick + 2 * SEC);             // al cerrar se sincroniza enseguida
    assert(gateTake(A, false)); gateDrop();

    assert(ask(A) == 1); s_during = normalPre; run(); assert(ask(A) == 0); appear(A); s_app = 0; refreshRunning("t");
    mockTick += 100 * SEC;
    assert(ask(A) == 1); s_during = slowPre; run();
    mockTick += LAUNCH_WINDOW + SEC;                      // no llego a abrirse: vuelve a ser tocable
    s_during = NULL; assert(gateTake(A, false)); gateDrop();
    assert(ask(A) == 1); s_during = alivePre; run(); s_during = NULL;
    mockTick += LAUNCH_WINDOW + SEC;

    s_result = SS_ERR_NET; doSync(OP_IDLE, 0); s_result = SS_OK; // servidor caido hace nada:
    assert(ask(A) == 0);                                  // ni se intenta, el juego abre al momento
    mockTick += DOWN_MEMORY + SEC; assert(ask(A) == 1); g_pre.state = PRE_NONE;

    u32 e = gateEpoch();                                  // que partidas pueden haber cambiado
    doSync(OP_IDLE, 0); assert(gateEpoch() == e);
    appear(X); assert(gateEpoch() != e); e = gateEpoch();
    s_app = 0; refreshRunning("t"); assert(gateEpoch() != e); e = gateEpoch();
    doSync(OP_APP, 0); assert(gateEpoch() != e);
    mockTick += LAUNCH_WINDOW + SEC;

    s_during = idleAsked; doSync(OP_IDLE, 0); g_pre.state = PRE_NONE;
    g_hook = false; s_during = idleNoWrite; doSync(OP_IDLE, 0);  // sin el pm modificado solo se lee
    bool app = false;
    mockCmd[0] = IPC_MakeHeader(SS_CMD_APPSYNC, 0, 0); handleCommand(&app);
    assert(app && g_appSessions == 1 && g_appAsked && gateCanWrite()); // con la app delante, si
    g_appSessions = 0; g_appAsked = false;
    g_hook = true; g_quietUntil = mockTick + SEC; s_during = idleQuiet; doSync(OP_IDLE, 0); // recien encendida

    s_during = NULL; s_media = MEDIATYPE_GAME_CARD; appear(A); // el cartucho no bloquea ni sincroniza
    assert(g_run.active && g_run.tid == 0);
    puts("gate: OK");
    return 0;
}
